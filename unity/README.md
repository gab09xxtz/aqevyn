# AQEVYN SDK for Unity

Copy Runtime/AqevynClient.cs into your Unity project's Assets folder.

## Quick start

Create the client once from a bootstrap MonoBehaviour:

    using AQEVYN;
    using UnityEngine;

    public class GameBootstrap : MonoBehaviour
    {
        private AqevynClient aqevyn;

        private void Awake()
        {
            aqevyn = AqevynClient.CreateFromLauncherEnvironment();
        }

        public void OnFirstWin()
        {
            aqevyn.Unlock("first_win",
                response => Debug.Log("AQEVYN: " + response),
                error => Debug.LogWarning(error));
        }
    }

## Methods

- GetGameAchievements(onSuccess, onError)
- GetPlayerAchievements(onSuccess, onError)
- Unlock(achievementId, onSuccess, onError)
- SetProgress(achievementId, progress, onSuccess, onError)

Callbacks receive the raw JSON response or an error message. The client refreshes the short-lived game token shortly before expiry. Concurrent requests share a single refresh operation.

## Requirements

- Unity with UnityWebRequest available.
- Start the game through AQEVYN Launcher.
- The AQEVYN Auth Worker and required D1 migrations must be deployed before live requests can succeed.

Never embed permanent developer or Worker secrets in a game build. Client-reported achievements are not anti-cheat proof; validate sensitive unlocks on a trusted game server.