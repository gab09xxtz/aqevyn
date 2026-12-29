# AQEVYN Game SDK — Language-independent API

Every official AQEVYN SDK uses this same HTTP contract. Any language or engine that can make HTTPS requests can integrate with AQEVYN.

## Base URL and authentication

- Base URL: AQEVYN_API_URL, without the trailing /api.
- Game: AQEVYN_GAME_SLUG.
- Authentication: Authorization: Bearer AQEVYN_ACHIEVEMENT_TOKEN.
- The token is short-lived, scoped to one player and one owned game, and supplied by AQEVYN Launcher.
- Refresh before expiry with POST /api/games/:slug/achievement-token/refresh, using the current game token as Bearer authorization and an empty JSON object as the body. The response includes accessToken.
- If a cached game token is rejected with HTTP 401 before its expiry, the JavaScript SDK refreshes it once and retries the request one time.

Do not send a player's long-lived account token from a game client. Never embed Worker secrets or permanent developer credentials in a game.

## Routes

| Method | Path | Purpose |
| --- | --- | --- |
| GET | /api/games/:slug/achievements | Achievement definitions for the game |
| GET | /api/players/me/achievements?game_slug=:slug | Current player's progress and unlocks |
| POST | /api/achievements/unlock | Unlock an achievement |
| POST | /api/achievements/progress | Update progress |
| POST | /api/games/:slug/achievement-token/refresh | Refresh the short-lived game token |

All requests use JSON and return JSON. URL-encode the game slug in path and query components.

## Request bodies

Unlock:

    {
      "game_slug": "my-game",
      "achievement_id": "first_win"
    }

Progress:

    {
      "game_slug": "my-game",
      "achievement_id": "collector",
      "progress": 3
    }

Progress must be a finite non-negative number. The Worker enforces monotonic progress and unlocks an achievement when its configured target is reached.

Unlock and progress requests may include an optional `metadata` JSON object:

    {
      "game_slug": "my-game",
      "achievement_id": "first_win",
      "metadata": { "source": "level_1" }
    }

## Response and errors

A successful response is the Worker JSON response. A non-2xx response is an error; SDKs should preserve the HTTP status and API error message/code when present. Network failures should be surfaced separately from API errors.

## Shared client behavior

- Timeouts: clients apply a request timeout. The JavaScript SDK defaults to 15 seconds and accepts `timeoutMs`.
- Retries: the JavaScript and .NET clients retry network errors, HTTP 429 and HTTP 5xx up to a configured limit, with exponential backoff. They do not retry other 4xx responses.
- 401 handling: the JavaScript SDK refreshes a cached JWT once and retries the request one time.
- Offline queue: every SDK can queue unlock and progress writes when the API is unreachable or returns 5xx, then replay them in order at the end of the session. Progress is monotonic and unlock is idempotent, so a replay after a newer update is safe.

## Local mock server

`tools/mock-server.mjs` implements this contract in memory for tests. See [tools/README.md](../tools/README.md).

## Security model

The game client is not a trusted environment. Players can modify local game files and API calls. Do not treat client-reported achievements as anti-cheat proof. Validate high-value or competitive unlocks on a trusted game server.