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
    ApiUrl = InApiUrl;
    while (ApiUrl.EndsWith(TEXT("/"))) ApiUrl.LeftChopInline(1);
    GameSlug = InGameSlug;
    AccessToken = InAccessToken;
    TokenExpiresAt = ReadJwtExpiry(AccessToken);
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

void FAqevynClient::GetGameAchievements(FCompletion Completion)
{
    AuthorizedRequest(TEXT("/api/games/") + EscapePath(GameSlug) + TEXT("/achievements"), TEXT("GET"), FString(), MoveTemp(Completion));
}

void FAqevynClient::GetPlayerAchievements(FCompletion Completion)
{
    AuthorizedRequest(TEXT("/api/players/me/achievements?game_slug=") + EscapePath(GameSlug), TEXT("GET"), FString(), MoveTemp(Completion));
}

void FAqevynClient::Unlock(const FString& AchievementId, FCompletion Completion)
{
    if (AchievementId.TrimStartAndEnd().IsEmpty())
    {
        Completion(false, TEXT("achievementId must be a non-empty string."));
        return;
    }
    TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("game_slug"), GameSlug);
    Body->SetStringField(TEXT("achievement_id"), AchievementId);
    AuthorizedRequest(TEXT("/api/achievements/unlock"), TEXT("POST"), MakeJson(Body), MoveTemp(Completion));
}

void FAqevynClient::SetProgress(const FString& AchievementId, double Progress, FCompletion Completion)
{
    if (AchievementId.TrimStartAndEnd().IsEmpty() || !FMath::IsFinite(Progress) || Progress < 0.0)
    {
        Completion(false, TEXT("achievementId and a finite non-negative progress value are required."));
        return;
    }
    TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("game_slug"), GameSlug);
    Body->SetStringField(TEXT("achievement_id"), AchievementId);
    Body->SetNumberField(TEXT("progress"), Progress);
    AuthorizedRequest(TEXT("/api/achievements/progress"), TEXT("POST"), MakeJson(Body), MoveTemp(Completion));
}

void FAqevynClient::AuthorizedRequest(const FString& Path, const FString& Verb, const FString& Body, FCompletion Completion)
{
    ResolveAccessToken([this, Path, Verb, Body, Completion = MoveTemp(Completion)](bool bOk, const FString& Token) mutable
    {
        if (!bOk)
        {
            Completion(false, Token);
            return;
        }
        Send(Path, Verb, Body, Token, MoveTemp(Completion));
    });
}

void FAqevynClient::ResolveAccessToken(TFunction<void(bool, const FString&)> Completion)
{
    if (AccessToken.IsEmpty())
    {
        Completion(false, TEXT("AQEVYN access token is unavailable."));
        return;
    }
    if (TokenExpiresAt == 0 || TokenExpiresAt > FDateTime::UtcNow().ToUnixTimestamp() + 120)
    {
        Completion(true, AccessToken);
        return;
    }

    RefreshWaiters.Add(MoveTemp(Completion));
    if (bRefreshInProgress) return;
    bRefreshInProgress = true;

    Send(TEXT("/api/games/") + EscapePath(GameSlug) + TEXT("/achievement-token/refresh"),
        TEXT("POST"), TEXT("{}"), AccessToken,
        [this](bool bOk, const FString& Response)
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
                    AccessToken = NewToken;
                    TokenExpiresAt = NewExpiry;
                    Result = AccessToken;
                }
            }

            bRefreshInProgress = false;
            TArray<TFunction<void(bool, const FString&)>> Waiters = MoveTemp(RefreshWaiters);
            RefreshWaiters.Reset();
            for (TFunction<void(bool, const FString&)>& Waiter : Waiters)
                Waiter(bSuccess, Result);
        });
}

void FAqevynClient::Send(const FString& Path, const FString& Verb, const FString& Body, const FString& Token, FCompletion Completion)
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
    TSharedRef<FCompletion> SharedCompletion = MakeShared<FCompletion>(MoveTemp(Completion));
    Request->OnProcessRequestComplete().BindLambda(
        [SharedCompletion](FHttpRequestPtr HttpRequest, FHttpResponsePtr Response, bool bConnected)
        {
            if (!bConnected || !Response.IsValid())
            {
                (*SharedCompletion)(false, TEXT("Could not reach the AQEVYN API."));
                return;
            }
            const int32 Status = Response->GetResponseCode();
            const FString Content = Response->GetContentAsString();
            if (Status < 200 || Status >= 300)
            {
                (*SharedCompletion)(false, FString::Printf(TEXT("AQEVYN API error (%d): %s"), Status, *Content));
                return;
            }
            (*SharedCompletion)(true, Content);
        });
    if (!Request->ProcessRequest())
        (*SharedCompletion)(false, TEXT("Could not start the AQEVYN HTTP request."));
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