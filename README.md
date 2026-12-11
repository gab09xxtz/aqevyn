# AQEVYN SDK

JavaScript SDK for connecting games to the AQEVYN platform.

> **Early development — v0.1.0.** This package is an initial SDK scaffold. The API routes documented below must be implemented and verified in the AQEVYN Worker before this SDK can be used against production.

## Installation

```bash
npm install aqevyn
```

## Quick start

```js
import { Aqevyn } from "aqevyn";

const aqevyn = new Aqevyn({
  apiUrl: "https://YOUR-AQEVYN-WORKER.example.workers.dev",
  gameSlug: "my-game",
  getAccessToken: async () => getTemporaryPlayerToken()
});

const achievements = await aqevyn.getGameAchievements();
await aqevyn.unlock("first_win");
await aqevyn.setProgress("collector", 3);
const playerAchievements = await aqevyn.getPlayerAchievements();
```

The game must obtain a short-lived, player-scoped access token through the AQEVYN launcher/integration. Do not put a permanent developer secret or Worker secret inside a game build.

## API

- `getGameAchievements()` — retrieves the achievement definitions for the configured game.
- `getPlayerAchievements()` — retrieves the current player's achievement state for the configured game.
- `unlock(achievementId, metadata?)` — reports an achievement unlock.
- `setProgress(achievementId, progress, metadata?)` — reports numeric progress.

All methods return the parsed JSON response from the API.

## Configuration

| Option | Required | Description |
| --- | --- | --- |
| `apiUrl` | Yes | Base URL of the AQEVYN API Worker. |
| `gameSlug` | Yes | Game slug registered in AQEVYN Developer Dashboard. |
| `getAccessToken` | Yes | Function returning a short-lived player access token. |
| `fetch` | No | Custom fetch implementation; defaults to global fetch. |

## API contract expected by this SDK

The first version expects these authenticated routes:

| Method | Route | Purpose |
| --- | --- | --- |
| GET | `/games/:gameSlug/achievements` | List game achievements |
| GET | `/players/me/achievements?game_slug=:gameSlug` | List current player's achievements |
| POST | `/achievements/unlock` | Unlock an achievement |
| POST | `/achievements/progress` | Update achievement progress |

The Worker should validate the token, player identity, game ownership, and that each achievement belongs to the configured game. These routes are an agreed initial contract, not a claim that the backend already exists.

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
- Use short-lived tokens scoped to the player and game.
- Client-reported achievements can be spoofed by modified game clients. The SDK is not an anti-cheat system; sensitive achievements need server-side verification.
- Treat `metadata` as untrusted input on the Worker.

## Development

Requires Node.js 18 or newer.

```bash
npm test
```

## License

MIT
