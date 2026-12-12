# AQEVYN SDK

Official game integrations for the AQEVYN platform. The SDKs share one language-independent HTTPS API and one authentication model, so achievements behave consistently across engines.

## Supported languages and engines

| Language / engine | Location | Status |
| --- | --- | --- |
| JavaScript / TypeScript | npm package aqevyn and src/ | v0.1.0 — existing implementation |
| Unity / C# | unity/ | Preview — source added, Unity build/runtime verification pending |
| Unreal Engine / C++ | unreal/ | Preview — plugin source added, Unreal build/runtime verification pending |
| Godot 4 / GDScript | godot/ | Preview — source added, Godot runtime verification pending |
| Other languages | docs/REST-API.md | Supported through the documented REST contract |

## JavaScript / TypeScript

The JavaScript package is currently in early development and has not been published to npm yet. Clone this repository and install it from the local folder while developing:

    npm install /path/to/aqevyn

When launched by AQEVYN Launcher:

    import { createAqevynFromLauncherEnvironment } from "aqevyn";

    const aqevyn = createAqevynFromLauncherEnvironment();
    const definitions = await aqevyn.getGameAchievements();
    await aqevyn.unlock("first_win");
    await aqevyn.setProgress("collector", 3);
    const playerState = await aqevyn.getPlayerAchievements();

See the JavaScript API and TypeScript declarations in src/.

## Unity

Copy unity/Runtime/AqevynClient.cs into your Unity project's Assets folder. See unity/README.md.

## Unreal Engine

Install the plugin from unreal/ into your project's Plugins directory. See unreal/README.md.

## Godot 4

Copy godot/addons/aqevyn/aqevyn_client.gd into your project at the same path. See godot/README.md.

## Shared authentication

AQEVYN Launcher injects these environment variables into the game process:

- AQEVYN_API_URL
- AQEVYN_GAME_SLUG
- AQEVYN_ACHIEVEMENT_TOKEN

The token is short-lived, scoped to one signed-in player and one owned game, and expires after 15 minutes. Official clients refresh it shortly before expiry. Games started outside AQEVYN Launcher need a supported token handoff; do not put permanent developer credentials in a game build.

The AQEVYN Auth Worker and its D1 migrations must be deployed before live requests can succeed. SDK source being present in this repository does not mean the production backend is activated.

## Shared API

All integrations use the same operations:

- Retrieve achievement definitions.
- Retrieve the current player's achievement state.
- Unlock an achievement.
- Update numeric progress.

The route and payload contract is documented in docs/REST-API.md.

## Security

Game clients are not trusted environments. Players can modify local game files and API calls. Client-reported achievements are not anti-cheat proof. Validate high-value or competitive unlocks on a trusted game server. Never embed Worker secrets or permanent developer credentials in a game.

## Development

JavaScript tests:

    npm test

The JavaScript test suite does not compile or runtime-test the Unity, Unreal, or Godot integrations. Those engine integrations remain preview until tested in their respective toolchains. JavaScript token refresh is single-flight: simultaneous requests share one refresh operation rather than racing multiple refresh calls.

## License

MIT
