# AQEVYN .NET SDK

A lightweight C# client for .NET 8+ applications and games. This is a standalone .NET library; it does not require Unity or Unreal Engine.

## Setup

Add the `dotnet/AqevynClient.cs` file to your project, or reference the project:

```xml
<ProjectReference Include="path/to/aqevyn/dotnet/Aqevyn.csproj" />
```

## Usage

Start the game from AQEVYN Launcher so it receives the scoped environment token:

```csharp
using AQEVYN;

using var aqevyn = AqevynClient.CreateFromLauncherEnvironment();

await aqevyn.UnlockAsync("first_win");
await aqevyn.SetProgressAsync("collector", 3);

var definitions = await aqevyn.GetGameAchievementsAsync();
var playerState = await aqevyn.GetPlayerAchievementsAsync();
```

For dependency injection or tests, pass an existing `HttpClient`:

```csharp
var aqevyn = new AqevynClient(apiUrl, gameSlug, accessToken, httpClient);
```

Metadata, retries and offline queue:

```csharp
var options = new AqevynOptions
{
    MaxRetries = 2,
    RetryDelay = TimeSpan.FromMilliseconds(300),
    QueueOnNetworkFailure = true
};
using var aqevyn = AqevynClient.CreateFromLauncherEnvironment(options: options);

await aqevyn.UnlockAsync("first_win", new { source = "level_1" });
await aqevyn.SetProgressAsync("collector", 3, new Dictionary<string, string> { ["zone"] = "forest" });

// Replay writes that failed while offline.
var result = await aqevyn.FlushPendingAsync();
```

## Behavior

- Uses the same REST endpoints and game-scoped JWT as the other AQEVYN clients.
- Refreshes the token shortly before expiry.
- Serializes concurrent refresh attempts with a semaphore.
- Supports cancellation through `CancellationToken`.
- Retries network errors, HTTP 429 and HTTP 5xx with exponential backoff (`AqevynOptions.MaxRetries`, `RetryDelay`).
- Can queue unlock and progress writes on network failure (`AqevynOptions.QueueOnNetworkFailure`) and replay them with `FlushPendingAsync()`.
- Accepts optional `metadata` on unlock and progress requests.
- Throws `AqevynApiException` for non-success API responses, including HTTP status and API code when present.
- Rejects malformed or non-expiring JWTs instead of silently treating them as permanent.

Do not store permanent developer credentials in a game build. Client-reported achievements are not anti-cheat proof; validate competitive unlocks on a trusted game server.
