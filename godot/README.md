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
- unlock(achievement_id: String) -> Dictionary
- set_progress(achievement_id: String, progress: float) -> Dictionary

Methods are asynchronous and must be called with await. Failed requests return a Dictionary containing _error and status.

## Requirements

- Godot 4.x.
- Launch the exported game through AQEVYN Launcher.
- The AQEVYN Auth Worker and required D1 migrations must be deployed for live requests.

Never embed permanent secrets in the exported game. Client-reported achievements are not a substitute for server-side validation.