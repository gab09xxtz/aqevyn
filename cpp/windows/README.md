# AQEVYN Windows C++ SDK

Header-only native C++17 client for Windows games and applications. It uses WinHTTP and the AQEVYN Launcher environment variables; no Unity or Unreal dependency is required.

## Setup

Copy \`include/aqevyn.hpp\` into your project and link WinHTTP.

- MSVC: add \`winhttp.lib\` to Linker → Input → Additional Dependencies.
- MinGW-w64: add \`-lwinhttp\`.

## Usage

\`\`\`cpp
#include "aqevyn.hpp"

aqevyn::Client aqevynClient;
std::string error;

if (!aqevynClient.initialize_from_launcher_environment(&error)) {
    // Log the error; the game can continue without achievement integration.
}

std::string response;
if (!aqevynClient.unlock("first_win", response, &error)) {
    // Log the error without blocking gameplay.
}
\`\`\`

The client also provides \`get_game_achievements\`, \`get_player_achievements\`, and \`set_progress\`.

## Important

- Start the game from AQEVYN Launcher so the scoped environment token is available.
- Requests are synchronous. Call the SDK from a worker/background thread, not the game's render or input thread.
- The client refreshes the scoped JWT shortly before expiry and rejects malformed tokens.
- The SDK is Windows-only and targets C++17.
- Do not embed permanent developer credentials. Client-reported achievements are not anti-cheat proof.
