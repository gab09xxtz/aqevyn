# AQEVYN SDK for Unreal Engine

This folder is an Unreal Engine runtime plugin. Copy the AQEVYN folder into your game's Plugins directory, enable the AQEVYN plugin, and add AQEVYN to the game's plugin dependencies if required by your project setup.

## Quick start (C++)

    #include "AqevynClient.h"

    FAqevynClient Aqevyn;

    FString Error;
    if (!Aqevyn.ConfigureFromLauncherEnvironment(Error))
    {
        UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
        return;
    }

    Aqevyn.Unlock(TEXT("first_win"), [](bool bSuccess, const FString& Result)
    {
        if (!bSuccess)
            UE_LOG(LogTemp, Warning, TEXT("AQEVYN: %s"), *Result);
    });

## Methods

- ConfigureFromLauncherEnvironment(Error)
- GetGameAchievements(Completion)
- GetPlayerAchievements(Completion)
- Unlock(AchievementId, Completion)
- SetProgress(AchievementId, Progress, Completion)

Completion receives a success flag and the raw JSON response or error message. Requests are asynchronous and use Unreal's HTTP module. The client refreshes the scoped game token shortly before expiry. Concurrent requests share a single refresh operation.

## Requirements

- Unreal Engine 5.x (plugin module uses Core, Engine, HTTP and Json modules).
- Start the game through AQEVYN Launcher.
- The AQEVYN Auth Worker and required D1 migrations must be deployed before live requests can succeed.

Do not embed permanent developer or Worker secrets in a game build. Client-reported achievements are not anti-cheat proof; validate sensitive unlocks on a trusted game server.