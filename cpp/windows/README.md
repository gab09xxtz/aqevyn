# AQEVYN Windows C++ SDK

Header-only native C++17 client for Windows games and applications. It uses WinHTTP and the AQEVYN Launcher environment variables; no Unity or Unreal dependency is required.

## Setup

Copy `include/aqevyn.hpp` into your project and link WinHTTP.

- MSVC: add `winhttp.lib` to Linker → Input → Additional Dependencies.
- MinGW-w64: add `-lwinhttp`.

## Usage

```cpp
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
```

The client also provides `get_game_achievements`, `get_player_achievements`, and `set_progress`.

## Metadata and offline queue

Pass an optional raw JSON object string as metadata:

```cpp
aqevynClient.unlock("first_win", "{\"source\":\"level_1\"}", response, &error);
aqevynClient.set_progress("collector", 3.0, "{\"zone\":\"forest\"}", response, &error);
```

Queue unlock and progress writes when the network fails, then replay them at the end of the session:

```cpp
aqevynClient.set_queue_on_network_failure(true);
// A queued write returns true and sets response to {"queued":true}.
aqevynClient.unlock("first_win", response, &error);
if (aqevynClient.pending_count() > 0) {
    aqevynClient.flush_pending(&error);
}
```

## Important

- Start the game from AQEVYN Launcher so the scoped environment token is available.
- Requests are synchronous. Call the SDK from a worker/background thread, not the game's render or input thread.
- The client refreshes the scoped JWT shortly before expiry and rejects malformed tokens.
- The SDK is Windows-only and targets C++17.
- Do not embed permanent developer credentials. Client-reported achievements are not anti-cheat proof.
