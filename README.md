# AQEVYN SDK

Official game integrations for the AQEVYN platform. The SDKs share one language-independent HTTPS API and one authentication model, so achievements behave consistently across languages and engines.

## Supported languages and engines

| Language / engine | Location | Status |
| --- | --- | --- |
| JavaScript / TypeScript | npm package \`aqevyn\` and \`src/\` | v0.1.0 — implementation and Node.js tests |
| C# / .NET 8+ | \`dotnet/\` | Standalone client added; smoke tests run in CI |
| C++ / Windows | \`cpp/windows/\` | Header-only native client; compile check in CI |
| Unity / C# | \`unity/\` | Preview — Unity build/runtime verification pending |
| Unreal Engine / C++ | \`unreal/\` | Preview — Unreal build/runtime verification pending |
| Godot 4 / GDScript | \`godot/\` | Preview — Godot runtime verification pending |
| Other languages | \`docs/REST-API.md\` | Supported through the documented REST contract |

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

## C# / .NET

The standalone .NET 8+ client does not require Unity or Unreal. See [dotnet/README.md](dotnet/README.md).

## C++ / Windows

The native C++17 client does not require Unreal Engine. See [cpp/windows/README.md](cpp/windows/README.md).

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

Run the JavaScript tests:

    npm test

Run the standalone .NET smoke tests:

    dotnet run --project dotnet/tests/Aqevyn.SmokeTests.csproj

The JavaScript and .NET test suites verify client behavior with mocked HTTP responses. The Windows C++ job compiles the header smoke test; it does not make live API requests. These checks do not prove that the production AQEVYN backend is deployed or that real player accounts can unlock achievements. Unity, Unreal, and Godot integrations remain previews until tested in their respective toolchains.

## License

MIT
