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

## Reliability and configuration

The client:
- Refreshes the scoped JWT shortly before expiry and retries once after an API `401`.
- Retries transient network errors, HTTP `429`, and HTTP `5xx` responses with bounded exponential backoff.
- Validates the API URL (HTTPS required; HTTP is accepted only for localhost development).
- Limits API response bodies to 2 MiB.
- Validates metadata as a JSON object before sending it.
- Serializes token refreshes and offline queue flushes to avoid duplicate concurrent work.

Configure retries and timeouts before making requests:

```cpp
aqevynClient.set_retry_policy(2, 300); // max retries, base delay in milliseconds
aqevynClient.set_request_timeouts(10000, 10000, 15000, 15000);
```

## Metadata and offline queue

Pass an optional valid JSON object string as metadata:

```cpp
aqevynClient.unlock("first_win", "{\"source\":\"level_1\"}", response, &error);
aqevynClient.set_progress("collector", 3.0, "{\"zone\":\"forest\"}", response, &error);
```

Queue unlock and progress writes when the network fails or the API returns a server error, then replay them at the end of the session:

```cpp
aqevynClient.set_queue_on_network_failure(true);
aqevynClient.set_max_pending_writes(1000); // default maximum
aqevynClient.unlock("first_win", response, &error);
// A queued write returns true and sets response to {"queued":true}.
if (aqevynClient.pending_count() > 0) {
    aqevynClient.flush_pending(&error);
}
```

The queue is in memory only. Persist it in the game if writes must survive a process restart.

## Important

- Start the game from AQEVYN Launcher so the scoped environment token is available.
- Requests are synchronous. Call the SDK from a worker/background thread, not the game's render or input thread.
- The SDK is Windows-only and targets C++17.
- Do not embed permanent developer credentials. Client-reported achievements are not anti-cheat proof.
- The Windows smoke check validates compilation and basic uninitialized-client behavior; it does not prove live backend compatibility.
