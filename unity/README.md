# AQEVYN SDK for Unity

Import the unity/ folder as a local package (Add package from disk, using unity/package.json), or copy Runtime/ into your Unity project's Assets folder. The package ships an .asmdef (AQEVYN.Runtime) and EditMode tests in unity/Tests.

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
- Unlock(achievementId, metadata, onSuccess, onError)
- SetProgress(achievementId, progress, onSuccess, onError)
- SetProgress(achievementId, progress, metadata, onSuccess, onError)
- FlushPending(onSuccess, onError)
- PendingCount (property)

Callbacks receive the raw JSON response or an error message. The client refreshes the short-lived game token shortly before expiry. Concurrent requests share a single refresh operation.

Metadata is a `Dictionary<string, string>`:

    aqevyn.Unlock("first_win", new Dictionary<string, string> { ["source"] = "level_1" },
        response => Debug.Log("AQEVYN: " + response),
        error => Debug.LogWarning(error));

The client does not keep callbacks alive after its GameObject is destroyed: `OnDestroy` clears refresh waiters and running coroutines stop with the object.

Set `aqevyn.QueueOnNetworkFailure = true` to queue unlock and progress writes when the API is unreachable or returns 5xx. A queued call invokes `onSuccess` with `{"queued":true}`. Replay at the end of the session:

    aqevyn.FlushPending(
        summary => Debug.Log("AQEVYN flush: " + summary),
        error => Debug.LogWarning(error));

## Requirements

- Unity with UnityWebRequest available.
- Start the game through AQEVYN Launcher.
- The AQEVYN Auth Worker and required D1 migrations must be deployed before live requests can succeed.

Never embed permanent developer or Worker secrets in a game build. Client-reported achievements are not anti-cheat proof; validate sensitive unlocks on a trusted game server.