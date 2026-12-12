class_name AqevynClient
extends RefCounted
## AQEVYN achievements client for Godot 4.
## Methods return Dictionaries. Errors contain "_error" and "status".

var api_url: String
var game_slug: String
var access_token: String
var token_expires_at: int = 0


static func create_from_launcher_environment() -> AqevynClient:
    var client := AqevynClient.new()
    var env := OS.get_environment("AQEVYN_API_URL")
    var slug := OS.get_environment("AQEVYN_GAME_SLUG")
    var token := OS.get_environment("AQEVYN_ACHIEVEMENT_TOKEN")
    if env.is_empty() or slug.is_empty() or token.is_empty():
        push_error("AQEVYN Launcher environment is missing. Start the game from AQEVYN Launcher.")
        return null
    client.configure(env, slug, token)
    return client


func configure(url: String, slug: String, token: String) -> void:
    api_url = url.trim_suffix("/")
    game_slug = slug
    access_token = token
    token_expires_at = _read_jwt_expiry(token)


func get_game_achievements() -> Dictionary:
    return await _authorized_request("/api/games/%s/achievements" % game_slug.uri_encode(), HTTPClient.METHOD_GET)


func get_player_achievements() -> Dictionary:
    return await _authorized_request("/api/players/me/achievements?game_slug=%s" % game_slug.uri_encode(), HTTPClient.METHOD_GET)


func unlock(achievement_id: String) -> Dictionary:
    if achievement_id.strip_edges().is_empty():
        return {"_error": "achievement_id must be a non-empty string.", "status": 0}
    return await _authorized_request("/api/achievements/unlock", HTTPClient.METHOD_POST, {
        "game_slug": game_slug,
        "achievement_id": achievement_id
    })


func set_progress(achievement_id: String, progress: float) -> Dictionary:
    if achievement_id.strip_edges().is_empty() or not is_finite(progress) or progress < 0.0:
        return {"_error": "achievement_id and a finite non-negative progress value are required.", "status": 0}
    return await _authorized_request("/api/achievements/progress", HTTPClient.METHOD_POST, {
        "game_slug": game_slug,
        "achievement_id": achievement_id,
        "progress": progress
    })


func _authorized_request(path: String, method: int, payload: Dictionary = {}) -> Dictionary:
    var token := await _resolve_access_token()
    if token.is_empty():
        return {"_error": "AQEVYN access token is unavailable or could not be refreshed.", "status": 0}
    return await _send(path, method, payload, token)


func _resolve_access_token() -> String:
    if access_token.is_empty():
        return ""
    if token_expires_at == 0 or token_expires_at > int(Time.get_unix_time_from_system()) + 120:
        return access_token

    var result := await _send(
        "/api/games/%s/achievement-token/refresh" % game_slug.uri_encode(),
        HTTPClient.METHOD_POST,
        {},
        access_token
    )
    if result.has("_error") or not result.has("accessToken"):
        return ""
    var renewed: String = str(result.get("accessToken", ""))
    var expiry := _read_jwt_expiry(renewed)
    if renewed.is_empty() or expiry == 0:
        return ""
    access_token = renewed
    token_expires_at = expiry
    return access_token


func _send(path: String, method: int, payload: Dictionary, token: String) -> Dictionary:
    var tree := Engine.get_main_loop() as SceneTree
    if tree == null:
        return {"_error": "AQEVYN requires an active SceneTree.", "status": 0}

    var http := HTTPRequest.new()
    tree.root.add_child(http)
    var headers := PackedStringArray([
        "Accept: application/json",
        "Content-Type: application/json",
        "Authorization: Bearer %s" % token
    ])
    var body := "" if method == HTTPClient.METHOD_GET else JSON.stringify(payload)
    var start_error := http.request(api_url + path, headers, method, body)
    if start_error != OK:
        http.queue_free()
        return {"_error": "Could not start AQEVYN HTTP request.", "status": 0}

    var completed: Array = await http.request_completed
    http.queue_free()
    var response_code: int = completed[1]
    var response_body: PackedByteArray = completed[3]
    var parsed: Variant = JSON.parse_string(response_body.get_string_from_utf8())
    if response_code < 200 or response_code >= 300:
        var message := "AQEVYN API request failed (%s)." % response_code
        if parsed is Dictionary:
            message = str(parsed.get("error", parsed.get("message", message)))
        return {"_error": message, "status": response_code}
    if parsed is Dictionary:
        return parsed
    return {"data": parsed, "status": response_code}


func _read_jwt_expiry(token: String) -> int:
    var parts := token.split(".")
    if parts.size() < 2:
        return 0
    var payload := parts[1].replace("-", "+").replace("_", "/")
    while payload.length() % 4 != 0:
        payload += "="
    var decoded := Marshalls.base64_to_raw(payload).get_string_from_utf8()
    var parsed: Variant = JSON.parse_string(decoded)
    if parsed is Dictionary:
        return int(parsed.get("exp", 0))
    return 0
