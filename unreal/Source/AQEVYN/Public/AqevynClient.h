#pragma once

#include "CoreMinimal.h"

class FJsonObject;

class AQEVYN_API FAqevynClient
{
public:
    using FCompletion = TFunction<void(bool bSuccess, const FString& JsonOrError)>;

    FAqevynClient();

    bool ConfigureFromLauncherEnvironment(FString& OutError);
    void Configure(const FString& InApiUrl, const FString& InGameSlug, const FString& InAccessToken);

    void GetGameAchievements(FCompletion Completion);
    void GetPlayerAchievements(FCompletion Completion);
    void Unlock(const FString& AchievementId, FCompletion Completion);
    void Unlock(const FString& AchievementId, const FString& MetadataJson, FCompletion Completion);
    void SetProgress(const FString& AchievementId, double Progress, FCompletion Completion);
    void SetProgress(const FString& AchievementId, double Progress, const FString& MetadataJson, FCompletion Completion);

    /** Queue unlock and progress writes when the API is unreachable or returns 5xx. */
    void SetQueueOnNetworkFailure(bool bEnabled);
    /** Number of write operations waiting in the offline queue. */
    int32 PendingCount() const;
    /** Replay queued writes in order. Completion receives {"sent":N,"remaining":M} on success. */
    void FlushPending(FCompletion Completion);

private:
    using FInternalCompletion = TFunction<void(bool bSuccess, const FString& Payload, bool bQueueable)>;

    struct FPendingOperation
    {
        FString Path;
        FString Body;
    };

    // Shared state keeps pending callbacks valid even if the client object is destroyed.
    struct FState
    {
        FString ApiUrl;
        FString GameSlug;
        FString AccessToken;
        int64 TokenExpiresAt = 0;
        bool bRefreshInProgress = false;
        bool bQueueOnNetworkFailure = false;
        TArray<TFunction<void(bool, const FString&)>> RefreshWaiters;
        TArray<FPendingOperation> Pending;
    };

    TSharedRef<FState> State;

    void AuthorizedRequest(const FString& Path, const FString& Verb, const FString& Body, bool bIsWrite, FCompletion Completion);
    static void ResolveAccessToken(const TSharedRef<FState>& StateRef, TFunction<void(bool, const FString&)> Completion);
    static void Send(const FString& ApiUrl, const FString& Path, const FString& Verb, const FString& Body, const FString& Token, FInternalCompletion Completion);
    static void FlushNext(const TSharedRef<FState>& StateRef, int32 Sent, FCompletion Completion);
    static int64 ReadJwtExpiry(const FString& Token);
    static FString EscapePath(const FString& Value);
    static FString MakeJson(const TSharedRef<FJsonObject>& Object);
    static bool ParseMetadata(const FString& MetadataJson, TSharedPtr<FJsonObject>& OutMetadata);
};
