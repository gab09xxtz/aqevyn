# AQEVYN SDK for Godot 4

Copy addons/aqevyn/aqevyn_client.gd into your project at the same path. Godot registers the AqevynClient global class after scanning the project.

## Quick start

    extends Node

    var aqevyn: AqevynClient

    func _ready() -> void:
        aqevyn = AqevynClient.create_from_launcher_environment()
        if aqevyn == null:
            return

    func on_first_win() -> void:
        var result := await aqevyn.unlock("first_win")
        if result.has("_error"):
            push_warning("AQEVYN: " + str(result["_error"]))

## Methods

- get_game_achievements() -> Dictionary
- get_player_achievements() -> Dictionary
- unlock(achievement_id: String, metadata: Dictionary = {}) -> Dictionary
- set_progress(achievement_id: String, progress: float, metadata: Dictionary = {}) -> Dictionary
- flush_pending() -> Dictionary
- pending_count() -> int

Methods are asynchronous and must be called with await. Failed requests return a Dictionary containing _error and status, plus code and details when the API provides them.

## Metadata and offline queue

    var result := await aqevyn.unlock("first_win", {"source": "level_1"})
    await aqevyn.set_progress("collector", 3.0, {"zone": "forest"})

Set `aqevyn.queue_on_network_failure = true` to queue unlock and progress writes when the API is unreachable or returns 5xx. A queued call returns `{"queued": true}`. Replay the queue at the end of the session:

    var flushed := await aqevyn.flush_pending()

Requests use a 15 second timeout.

## Requirements

- Godot 4.x.
- Launch the exported game through AQEVYN Launcher.
- The AQEVYN Auth Worker and required D1 migrations must be deployed for live requests.

Never embed permanent secrets in the exported game. Client-reported achievements are not a substitute for server-side validation.