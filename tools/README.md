# Shared AQEVYN mock server

`tools/mock-server.mjs` implements the contract in [docs/REST-API.md](../docs/REST-API.md) in memory. Every SDK can point to it for local tests and smoke checks.

It is a test tool, not a backend. Data lives only in memory and no request is verified with a real signature.

## Run it

    npm run mock-server
    node tools/mock-server.mjs --port 8787

The server prints the three launcher variables to use:

    AQEVYN_API_URL=http://127.0.0.1:8787
    AQEVYN_GAME_SLUG=demo-game
    AQEVYN_ACHIEVEMENT_TOKEN=<a short-lived JWT-shaped token>

Start a game or a test with these variables in its environment. The server provides the `first_win` and `collector` achievements.

## What it covers

- Bearer authentication with an `exp` check.
- `GET /api/games/:slug/achievements`
- `GET /api/players/me/achievements?game_slug=:slug`
- `POST /api/achievements/unlock`
- `POST /api/achievements/progress`, with monotonic progress and automatic unlock at the target
- `POST /api/games/:slug/achievement-token/refresh`
- `GET /health` for readiness checks

## Use it from tests

JavaScript tests start the server in-process:

    import { startMockServer, createMockToken } from "../tools/mock-server.mjs";

Other languages can run `node tools/mock-server.mjs --port 8787` in CI and read the three variables from the output.

## Not covered

The mock server always answers fast and never returns 429 or 5xx. Tests for retries, timeouts and the offline queue use a failing HTTP stub or a stopped server.
