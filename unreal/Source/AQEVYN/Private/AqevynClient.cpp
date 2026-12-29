#include "AqevynClient.h"

#include "HttpModule.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Base64.h"
#include "Misc/DateTime.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Containers/StringConv.h"

FAqevynClient::FAqevynClient()
    : State(MakeShared<FState>())
{
}

bool FAqevynClient::ConfigureFromLauncherEnvironment(FString& OutError)
{
    const FString Url = FPlatformMisc::GetEnvironmentVariable(TEXT("AQEVYN_API_URL"));
    const FString Slug = FPlatformMisc::GetEnvironmentVariable(TEXT("AQEVYN_GAME_SLUG"));
    const FString Token = FPlatformMisc::GetEnvironmentVariable(TEXT("AQEVYN_ACHIEVEMENT_TOKEN"));
    if (Url.IsEmpty() || Slug.IsEmpty() || Token.IsEmpty())
    {
        OutError = TEXT("AQEVYN Launcher environment is missing. Start this game from AQEVYN Launcher.");
        return false;
    }
    Configure(Url, Slug, Token);
    OutError.Empty();
    return true;
}

void FAqevynClient::Configure(const FString& InApiUrl, const FString& InGameSlug, const FString& InAccessToken)
{
    State->ApiUrl = InApiUrl;
    while (State->ApiUrl.EndsWith(TEXT("/"))) State->ApiUrl.LeftChopInline(1);
    State->GameSlug = InGameSlug;
    State->AccessToken = InAccessToken;
    State->TokenExpiresAt = ReadJwtExpiry(State->AccessToken);
}

void FAqevynClient::SetQueueOnNetworkFailure(bool bEnabled)
{
    State->bQueueOnNetworkFailure = bEnabled;
}

int32 FAqevynClient::PendingCount() const
{
    return State->Pending.Num();
}

FString FAqevynClient::EscapePath(const FString& Value)
{
    return FGenericPlatformHttp::UrlEncode(Value);
}

FString FAqevynClient::MakeJson(const TSharedRef<FJsonObject>& Object)
{
    FString Output;
    const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Output);
    FJsonSerializer::Serialize(Object, Writer);
    return Output;
}

bool FAqevynClient::ParseMetadata(const FString& MetadataJson, TSharedPtr<FJsonObject>& OutMetadata)
{
    if (MetadataJson.TrimStartAndEnd().IsEmpty())
    {
        OutMetadata.Reset();
        return true;
    }
    TSharedPtr<FJsonObject> Parsed;
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(MetadataJson);
    if (!FJsonSerializer::Deserialize(Reader, Parsed) || !Parsed.IsValid())
    {
        return false;
    }
    OutMetadata = Parsed;
    return true;
}

void FAqevynClient::GetGameAchievements(FCompletion Completion)
{
    AuthorizedRequest(TEXT("/api/games/") + EscapePath(State->GameSlug) + TEXT("/achievements"), TEXT("GET"), FString(), false, MoveTemp(Completion));
}

void FAqevynClient::GetPlayerAchievements(FCompletion Completion)
{
    AuthorizedRequest(TEXT("/api/players/me/achievements?game_slug=") + EscapePath(State->GameSlug), TEXT("GET"), FString(), false, MoveTemp(Completion));
}

void FAqevynClient::Unlock(const FString& AchievementId, FCompletion Completion)
{
    Unlock(AchievementId, FString(), MoveTemp(Completion));
}

void FAqevynClient::Unlock(const FString& AchievementId, const FString& MetadataJson, FCompletion Completion)
{
    if (AchievementId.TrimStartAndEnd().IsEmpty())
    {
        Completion(false, TEXT("achievementId must be a non-empty string."));
        return;
    }
    TSharedPtr<FJsonObject> Metadata;
    if (!ParseMetadata(MetadataJson, Metadata))
    {
        Completion(false, TEXT("metadata must be a valid JSON object."));
        return;
    }
    TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("game_slug"), State->GameSlug);
    Body->SetStringField(TEXT("achievement_id"), AchievementId);
    if (Metadata.IsValid()) Body->SetObjectField(TEXT("metadata"), Metadata);
    AuthorizedRequest(TEXT("/api/achievements/unlock"), TEXT("POST"), MakeJson(Body), true, MoveTemp(Completion));
}

void FAqevynClient::SetProgress(const FString& AchievementId, double Progress, FCompletion Completion)
{
    SetProgress(AchievementId, Progress, FString(), MoveTemp(Completion));
}

void FAqevynClient::SetProgress(const FString& AchievementId, double Progress, const FString& MetadataJson, FCompletion Completion)
{
    if (AchievementId.TrimStartAndEnd().IsEmpty() || !FMath::IsFinite(Progress) || Progress < 0.0)
    {
        Completion(false, TEXT("achievementId and a finite non-negative progress value are required."));
        return;
    }
    TSharedPtr<FJsonObject> Metadata;
    if (!ParseMetadata(MetadataJson, Metadata))
    {
        Completion(false, TEXT("metadata must be a valid JSON object."));
        return;
    }
    TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("game_slug"), State->GameSlug);
    Body->SetStringField(TEXT("achievement_id"), AchievementId);
    Body->SetNumberField(TEXT("progress"), Progress);
    if (Metadata.IsValid()) Body->SetObjectField(TEXT("metadata"), Metadata);
    AuthorizedRequest(TEXT("/api/achievements/progress"), TEXT("POST"), MakeJson(Body), true, MoveTemp(Completion));
}

void FAqevynClient::FlushPending(FCompletion Completion)
{
    FlushNext(State, 0, MoveTemp(Completion));
}

void FAqevynClient::FlushNext(const TSharedRef<FState>& StateRef, int32 Sent, FCompletion Completion)
{
    if (StateRef->Pending.Num() == 0)
    {
        Completion(true, FString::Printf(TEXT("{\"sent\":%d,\"remaining\":0}"), Sent));
        return;
    }

    const FPendingOperation Operation = StateRef->Pending[0];
    ResolveAccessToken(StateRef, [StateRef, Operation, Sent, Completion = MoveTemp(Completion)](bool bOk, const FString& TokenOrError) mutable
    {
        if (!bOk)
        {
            Completion(false, TokenOrError);
            return;
        }
        Send(StateRef->ApiUrl, Operation.Path, TEXT("POST"), Operation.Body, TokenOrError,
            [StateRef, Operation, Sent, Completion = MoveTemp(Completion)](bool bSuccess, const FString& Response, bool bQueueable) mutable
            {
                if (!bSuccess)
                {
                    Completion(false, Response);
                    return;
                }
                if (StateRef->Pending.Num() > 0 &&
                    StateRef->Pending[0].Path == Operation.Path &&
                    StateRef->Pending[0].Body == Operation.Body)
                {
                    StateRef->Pending.RemoveAt(0);
                }
                FlushNext(StateRef, Sent + 1, MoveTemp(Completion));
            });
    });
}

void FAqevynClient::AuthorizedRequest(const FString& Path, const FString& Verb, const FString& Body, bool bIsWrite, FCompletion Completion)
{
    TSharedRef<FState> StateRef = State;
    ResolveAccessToken(StateRef, [StateRef, Path, Verb, Body, bIsWrite, Completion = MoveTemp(Completion)](bool bOk, const FString& TokenOrError) mutable
    {
        if (!bOk)
        {
            Completion(false, TokenOrError);
            return;
        }
        Send(StateRef->ApiUrl, Path, Verb, Body, TokenOrError,
            [StateRef, Path, Body, bIsWrite, Completion = MoveTemp(Completion)](bool bSuccess, const FString& Response, bool bQueueable) mutable
            {
                if (bSuccess)
                {
                    Completion(true, Response);
                    return;
                }
                if (bIsWrite && StateRef->bQueueOnNetworkFailure && bQueueable)
                {
                    StateRef->Pending.Add(FPendingOperation{ Path, Body });
                    Completion(true, TEXT("{\"queued\":true}"));
                    return;
                }
                Completion(false, Response);
            });
    });
}

void FAqevynClient::ResolveAccessToken(const TSharedRef<FState>& StateRef, TFunction<void(bool, const FString&)> Completion)
{
    if (StateRef->AccessToken.IsEmpty())
    {
        Completion(false, TEXT("AQEVYN access token is unavailable."));
        return;
    }
    if (StateRef->TokenExpiresAt == 0 || StateRef->TokenExpiresAt > FDateTime::UtcNow().ToUnixTimestamp() + 120)
    {
        Completion(true, StateRef->AccessToken);
        return;
    }

    StateRef->RefreshWaiters.Add(MoveTemp(Completion));
    if (StateRef->bRefreshInProgress) return;
    StateRef->bRefreshInProgress = true;

    Send(StateRef->ApiUrl, TEXT("/api/games/") + EscapePath(StateRef->GameSlug) + TEXT("/achievement-token/refresh"),
        TEXT("POST"), TEXT("{}"), StateRef->AccessToken,
        [StateRef](bool bOk, const FString& Response, bool bQueueable)
        {
            bool bSuccess = bOk;
            FString Result = Response;
            if (bSuccess)
            {
                TSharedPtr<FJsonObject> Json;
                const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Response);
                FString NewToken;
                if (FJsonSerializer::Deserialize(Reader, Json) && Json.IsValid())
                    Json->TryGetStringField(TEXT("accessToken"), NewToken);
                const int64 NewExpiry = ReadJwtExpiry(NewToken);
                if (NewToken.IsEmpty() || NewExpiry == 0)
                {
                    bSuccess = false;
                    Result = TEXT("AQEVYN returned an invalid refreshed game token.");
                }
                else
                {
                    StateRef->AccessToken = NewToken;
                    StateRef->TokenExpiresAt = NewExpiry;
                    Result = StateRef->AccessToken;
                }
            }

            StateRef->bRefreshInProgress = false;
            TArray<TFunction<void(bool, const FString&)>> Waiters = MoveTemp(StateRef->RefreshWaiters);
            StateRef->RefreshWaiters.Reset();
            for (TFunction<void(bool, const FString&)>& Waiter : Waiters)
            {
                if (Waiter) Waiter(bSuccess, Result);
            }
        });
}

void FAqevynClient::Send(const FString& ApiUrl, const FString& Path, const FString& Verb, const FString& Body, const FString& Token, FInternalCompletion Completion)
{
    TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
    Request->SetURL(ApiUrl + Path);
    Request->SetVerb(Verb);
    Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
    Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Token);
    if (!Body.IsEmpty())
    {
        Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
        Request->SetContentAsString(Body);
    }
    TSharedRef<FInternalCompletion> SharedCompletion = MakeShared<FInternalCompletion>(MoveTemp(Completion));
    Request->OnProcessRequestComplete().BindLambda(
        [SharedCompletion](FHttpRequestPtr HttpRequest, FHttpResponsePtr Response, bool bConnected)
        {
            if (!bConnected || !Response.IsValid())
            {
                (*SharedCompletion)(false, TEXT("Could not reach the AQEVYN API."), true);
                return;
            }
            const int32 Status = Response->GetResponseCode();
            const FString Content = Response->GetContentAsString();
            if (Status < 200 || Status >= 300)
            {
                const bool bQueueable = Status == 429 || Status >= 500;
                (*SharedCompletion)(false, FString::Printf(TEXT("AQEVYN API error (%d): %s"), Status, *Content), bQueueable);
                return;
            }
            (*SharedCompletion)(true, Content, false);
        });
    if (!Request->ProcessRequest())
        (*SharedCompletion)(false, TEXT("Could not start the AQEVYN HTTP request."), true);
}

int64 FAqevynClient::ReadJwtExpiry(const FString& Token)
{
    TArray<FString> Parts;
    Token.ParseIntoArray(Parts, TEXT("."), true);
    if (Parts.Num() < 2) return 0;

    FString Payload = Parts[1];
    Payload.ReplaceInline(TEXT("-"), TEXT("+"));
    Payload.ReplaceInline(TEXT("_"), TEXT("/"));
    while (Payload.Len() % 4 != 0) Payload.AppendChar(TEXT('='));

    TArray<uint8> Bytes;
    if (!FBase64::Decode(Payload, Bytes)) return 0;
    Bytes.Add(0);
    FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()));
    const FString JsonText(Converted.Length(), Converted.Get());

    TSharedPtr<FJsonObject> Json;
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
    if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid()) return 0;
    double Expiry = 0.0;
    return Json->TryGetNumberField(TEXT("exp"), Expiry) ? static_cast<int64>(Expiry) : 0;
}
