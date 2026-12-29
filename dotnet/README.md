# AQEVYN .NET SDK

Official standalone C# client for the AQEVYN game-achievement API. Targets .NET 8 and does not require Unity or Unreal Engine.

## Install

Once the package is published:

\`\`\`bash
dotnet add package aqevyn-dotnet
\`\`\`

For repository development, reference \`Aqevyn.csproj\` directly.

## Quick start

Launch the game through AQEVYN Launcher. The launcher supplies a short-lived, game-scoped token through environment variables:

- \`AQEVYN_API_URL\`
- \`AQEVYN_GAME_SLUG\`
- \`AQEVYN_ACHIEVEMENT_TOKEN\`

\`\`\`csharp
using AQEVYN;

using var aqevyn = AqevynClient.CreateFromLauncherEnvironment();

var definitions = await aqevyn.GetGameAchievementsAsync();
var playerState = await aqevyn.GetPlayerAchievementsAsync();

await aqevyn.UnlockAsync("first_win");
await aqevyn.SetProgressAsync("collector", 3);
\`\`\`

## Existing HttpClient / dependency injection

\`\`\`csharp
var client = new AqevynClient(
    apiUrl,
    gameSlug,
    shortLivedGameToken,
    httpClient,
    new AqevynOptions { RequestTimeout = TimeSpan.FromSeconds(10) });
\`\`\`

When an \`HttpClient\` is supplied, its lifetime and configuration remain the caller's responsibility. The SDK does not dispose it.

## Options and offline queue

\`\`\`csharp
var options = new AqevynOptions
{
    MaxRetries = 2,
    RetryDelay = TimeSpan.FromMilliseconds(300),
    RequestTimeout = TimeSpan.FromSeconds(15),
    QueueOnNetworkFailure = true
};

using var client = AqevynClient.CreateFromLauncherEnvironment(options: options);

await client.UnlockAsync("first_win", new { source = "level_1" });
await client.SetProgressAsync("collector", 3, new { zone = "forest" });

var result = await client.FlushPendingAsync();
Console.WriteLine($"Sent: {result.Sent}; remaining: {result.Remaining}");
\`\`\`

The optional queue is in memory only: it is lost when the process exits. Flush it when connectivity returns and before the game exits. A queued result contains \`{ "queued": true }\`; it is not confirmation that the server accepted the achievement.

## Behavior

- Refreshes the short-lived token shortly before expiry.
- On HTTP 401, refreshes the token and retries the failed request once.
- Coordinates concurrent token refreshes so parallel requests share the refreshed token.
- Supports cancellation through \`CancellationToken\`.
- Applies a 15-second per-request timeout by default.
- Retries network errors, HTTP 408, HTTP 429 and HTTP 5xx with exponential backoff.
- Preserves API status code and optional error code in \`AqevynApiException\`.
- Supports optional JSON metadata for unlock and progress requests.
- Validates achievement IDs, progress values, API URL and token expiry.

## Errors

Catch \`AqevynApiException\` for HTTP errors and inspect \`StatusCode\` and \`Code\`. Catch \`AqevynException\` for SDK, network, timeout, or configuration errors. Cancellation requested by the caller is propagated as \`OperationCanceledException\`.

## Security notes

- Never ship permanent developer credentials or Worker secrets inside a game.
- The launcher token is short-lived and scoped to one player and one game.
- A game client is controlled by the player. Client-reported achievements are not proof against cheating. Validate competitive or high-value unlocks on a trusted game server.
- Use HTTPS for production API URLs. Plain HTTP is accepted only for loopback development.
- The offline queue is not durable and does not guarantee delivery.

## Build and test

From the repository root:

\`\`\`bash
dotnet run --project dotnet/tests/Aqevyn.SmokeTests.csproj
dotnet pack dotnet/Aqevyn.csproj -c Release
\`\`\`

The tests use a mocked HTTP handler. They validate client behavior, not production backend availability.
