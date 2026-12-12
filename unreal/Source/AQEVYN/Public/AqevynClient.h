#pragma once

#include "CoreMinimal.h"

class FJsonObject;

class AQEVYN_API FAqevynClient
{
public:
    using FCompletion = TFunction<void(bool bSuccess, const FString& JsonOrError)>;

    bool ConfigureFromLauncherEnvironment(FString& OutError);
    void Configure(const FString& InApiUrl, const FString& InGameSlug, const FString& InAccessToken);

    void GetGameAchievements(FCompletion Completion);
    void GetPlayerAchievements(FCompletion Completion);
    void Unlock(const FString& AchievementId, FCompletion Completion);
    void SetProgress(const FString& AchievementId, double Progress, FCompletion Completion);

private:
    FString ApiUrl;
    FString GameSlug;
    FString AccessToken;
    int64 TokenExpiresAt = 0;
    bool bRefreshInProgress = false;
    TArray<TFunction<void(bool, const FString&)>> RefreshWaiters;

    void AuthorizedRequest(const FString& Path, const FString& Verb, const FString& Body, FCompletion Completion);
    void ResolveAccessToken(TFunction<void(bool, const FString&)> Completion);
    void Send(const FString& Path, const FString& Verb, const FString& Body, const FString& Token, FCompletion Completion);
    static int64 ReadJwtExpiry(const FString& Token);
    static FString EscapePath(const FString& Value);
    static FString MakeJson(const TSharedRef<FJsonObject>& Object);
};