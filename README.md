# AQEVYN SDK

JavaScript SDK for connecting games to the AQEVYN platform.

> **Early development — v0.1.0.** The first Worker integration is implemented on the AQEVYN `launcher-desktop` branch. It still needs to be deployed and its D1 migration applied before production use.

## Installation

```bash
npm install aqevyn
```

## Quick start

When the game is started by AQEVYN Launcher, the SDK can read its short-lived game token automatically:

```js
import { createAqevynFromLauncherEnvironment } from "aqevyn";

const aqevyn = createAqevynFromLauncherEnvironment();
const achievements = await aqevyn.getGameAchievements();
await aqevyn.unlock("first_win");
await aqevyn.setProgress("collector", 3);
const playerAchievements = await aqevyn.getPlayerAchievements();
```

For custom launchers or test environments, configure the client explicitly:

```js
import { Aqevyn } from "aqevyn";

const aqevyn = new Aqevyn({
  apiUrl: "https://aqevyn-auth-api.gfurceri9.workers.dev",
  gameSlug: "my-game",
  getAccessToken: async () => getShortLivedAchievementToken()
});
```

AQEVYN Launcher injects `AQEVYN_API_URL`, `AQEVYN_GAME_SLUG`, and `AQEVYN_ACHIEVEMENT_TOKEN` into the game process. The token is scoped to the signed-in player and one owned game, expires after 15 minutes, and is automatically renewed by the SDK while the game session remains active. Games started outside the Launcher must provide their own supported token handoff.

The game must obtain its token through the authenticated AQEVYN Launcher integration. The launcher exchanges the player's normal account session for a short-lived token scoped to one owned game. Never put a permanent developer secret or Worker secret inside a game build.

## API

- `getGameAchievements()` — retrieves achievement definitions for the configured game.
- `getPlayerAchievements()` — retrieves the current player's achievement state.
- `unlock(achievementId, metadata?)` — reports an achievement unlock.
- `setProgress(achievementId, progress, metadata?)` — reports numeric progress. Progress is monotonic; when it reaches a configured target, the Worker unlocks the achievement.

All methods return the parsed JSON response from the API.

## Worker routes

The SDK calls these authenticated routes (the SDK adds the `/api` prefix):

| Method | Route | Purpose |
| --- | --- | --- |
| POST | `/api/games/:slug/achievement-token` | Launcher exchanges a signed-in player's session for a short-lived, game-scoped token |
| GET | `/api/games/:slug/achievements` | List achievement definitions |
| GET | `/api/players/me/achievements?game_slug=:slug` | List the player's progress and unlocks |
| POST | `/api/achievements/unlock` | Unlock an achievement |
| POST | `/api/achievements/progress` | Update progress |
| GET | `/api/publisher/games/:slug/achievements` | List a publisher's achievement definitions |
| POST | `/api/publisher/games/:slug/achievements` | Create an achievement definition |

The token exchange endpoint requires the player's normal AQEVYN account token and verifies that the player owns the published game. The returned token expires after 15 minutes and is restricted to that player and game. The game SDK must receive this scoped token from the launcher integration; it must not receive the player's long-lived account token directly.

Achievement IDs are developer-defined lowercase keys (2–64 characters using letters, numbers, underscores or hyphens). Definitions support title, description, HTTPS icon URL, points, hidden status, and an optional numeric progress target.

## Configuration

| Option | Required | Description |
| --- | --- | --- |
| `apiUrl` | Yes | Base origin of the AQEVYN API Worker, without `/api` or a trailing slash. |
| `gameSlug` | Yes | Game slug registered in AQEVYN. |
| `getAccessToken` | Yes | Function returning the short-lived game-scoped token supplied by the launcher. |
| `fetch` | No | Custom fetch implementation; defaults to global fetch. |

## Error handling

The SDK exports `AqevynError` for client/configuration/network errors and `AqevynApiError` for non-success HTTP responses. The latter exposes `status`, `code`, and `details` when supplied by the API.

```js
import { Aqevyn, AqevynApiError } from "aqevyn";

try {
  await aqevyn.unlock("first_win");
} catch (error) {
  if (error instanceof AqevynApiError) {
    console.error(error.status, error.code, error.message);
  } else {
    console.error(error);
  }
}
```

## Security notes

- Never embed permanent secrets in a game client.
- Use only short-lived tokens scoped to one player and one game.
- Client-reported achievements can be spoofed by modified game clients. The SDK is not an anti-cheat system; sensitive achievements need server-side verification.
- Treat `metadata` as untrusted input. Metadata is accepted for forward compatibility and is not stored by the initial Worker implementation.

## Development

Requires Node.js 18 or newer.

```bash
npm test
```

## License

MIT
