using System.Net;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;

namespace AQEVYN;

/// <summary>Client for AQEVYN game achievements. Requires the short-lived token injected by AQEVYN Launcher.</summary>
public sealed class AqevynClient : IDisposable
{
    private readonly HttpClient _http;
    private readonly bool _ownsHttp;
    private readonly string _apiUrl;
    private readonly string _gameSlug;
    private readonly SemaphoreSlim _tokenLock = new(1, 1);
    private string? _accessToken;
    private long _tokenExpiresAt;

    public AqevynClient(string apiUrl, string gameSlug, string accessToken, HttpClient? httpClient = null)
    {
        if (!Uri.TryCreate(apiUrl, UriKind.Absolute, out var uri) ||
            (uri.Scheme != Uri.UriSchemeHttps && uri.Scheme != Uri.UriSchemeHttp))
            throw new ArgumentException("A valid HTTP(S) apiUrl is required.", nameof(apiUrl));
        if (string.IsNullOrWhiteSpace(gameSlug)) throw new ArgumentException("gameSlug is required.", nameof(gameSlug));
        if (string.IsNullOrWhiteSpace(accessToken)) throw new ArgumentException("accessToken is required.", nameof(accessToken));

        _apiUrl = apiUrl.TrimEnd('/');
        _gameSlug = gameSlug;
        _accessToken = accessToken;
        _tokenExpiresAt = ReadJwtExpiry(accessToken);
        _http = httpClient ?? new HttpClient();
        _ownsHttp = httpClient is null;
    }

    public static AqevynClient CreateFromLauncherEnvironment(HttpClient? httpClient = null)
    {
        var apiUrl = Environment.GetEnvironmentVariable("AQEVYN_API_URL");
        var gameSlug = Environment.GetEnvironmentVariable("AQEVYN_GAME_SLUG");
        var token = Environment.GetEnvironmentVariable("AQEVYN_ACHIEVEMENT_TOKEN");
        if (string.IsNullOrWhiteSpace(apiUrl) || string.IsNullOrWhiteSpace(gameSlug) || string.IsNullOrWhiteSpace(token))
            throw new AqevynException("AQEVYN Launcher environment is missing. Start the game from AQEVYN Launcher.");
        return new AqevynClient(apiUrl, gameSlug, token, httpClient);
    }

    public Task<JsonElement> GetGameAchievementsAsync(CancellationToken cancellationToken = default) =>
        SendAsync($"/api/games/{Uri.EscapeDataString(_gameSlug)}/achievements", HttpMethod.Get, null, cancellationToken);

    public Task<JsonElement> GetPlayerAchievementsAsync(CancellationToken cancellationToken = default) =>
        SendAsync($"/api/players/me/achievements?game_slug={Uri.EscapeDataString(_gameSlug)}", HttpMethod.Get, null, cancellationToken);

    public Task<JsonElement> UnlockAsync(string achievementId, CancellationToken cancellationToken = default)
    {
        ValidateAchievementId(achievementId);
        return SendAsync("/api/achievements/unlock", HttpMethod.Post, new
        {
            game_slug = _gameSlug,
            achievement_id = achievementId
        }, cancellationToken);
    }

    public Task<JsonElement> SetProgressAsync(string achievementId, double progress, CancellationToken cancellationToken = default)
    {
        ValidateAchievementId(achievementId);
        if (!double.IsFinite(progress) || progress < 0)
            throw new ArgumentOutOfRangeException(nameof(progress), "Progress must be finite and greater than or equal to zero.");
        return SendAsync("/api/achievements/progress", HttpMethod.Post, new
        {
            game_slug = _gameSlug,
            achievement_id = achievementId,
            progress
        }, cancellationToken);
    }

    private static void ValidateAchievementId(string achievementId)
    {
        if (string.IsNullOrWhiteSpace(achievementId))
            throw new ArgumentException("achievementId must be a non-empty string.", nameof(achievementId));
    }

    private async Task<string> ResolveAccessTokenAsync(CancellationToken cancellationToken)
    {
        await _tokenLock.WaitAsync(cancellationToken).ConfigureAwait(false);
        try
        {
            if (string.IsNullOrWhiteSpace(_accessToken))
                throw new AqevynException("AQEVYN access token is unavailable.");

            if (_tokenExpiresAt == 0)
                throw new AqevynException("AQEVYN supplied an invalid game token.");

            if (_tokenExpiresAt > DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 120)
                return _accessToken;

            using var request = new HttpRequestMessage(HttpMethod.Post,
                $"{_apiUrl}/api/games/{Uri.EscapeDataString(_gameSlug)}/achievement-token/refresh");
            request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", _accessToken);
            request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/json"));
            request.Content = new StringContent("{}", Encoding.UTF8, "application/json");

            using var response = await _http.SendAsync(request, cancellationToken).ConfigureAwait(false);
            var raw = await response.Content.ReadAsStringAsync(cancellationToken).ConfigureAwait(false);
            using var json = ParseJson(raw);
            if (!response.IsSuccessStatusCode)
                throw CreateApiException(response.StatusCode, json.RootElement);

            if (!json.RootElement.TryGetProperty("accessToken", out var tokenValue) ||
                tokenValue.ValueKind != JsonValueKind.String ||
                string.IsNullOrWhiteSpace(tokenValue.GetString()))
                throw new AqevynException("AQEVYN returned an invalid refreshed game token.");

            var renewedToken = tokenValue.GetString()!;
            var expiry = ReadJwtExpiry(renewedToken);
            if (expiry == 0)
                throw new AqevynException("AQEVYN returned a refreshed token with an invalid expiry.");

            _accessToken = renewedToken;
            _tokenExpiresAt = expiry;
            return renewedToken;
        }
        catch (HttpRequestException ex)
        {
            throw new AqevynException("Could not reach the AQEVYN API while refreshing the game session.", ex);
        }
        finally
        {
            _tokenLock.Release();
        }
    }

    private async Task<JsonElement> SendAsync(string path, HttpMethod method, object? payload, CancellationToken cancellationToken)
    {
        var token = await ResolveAccessTokenAsync(cancellationToken).ConfigureAwait(false);
        using var request = new HttpRequestMessage(method, _apiUrl + path);
        request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", token);
        request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/json"));
        if (payload is not null)
            request.Content = new StringContent(JsonSerializer.Serialize(payload), Encoding.UTF8, "application/json");

        try
        {
            using var response = await _http.SendAsync(request, cancellationToken).ConfigureAwait(false);
            var raw = await response.Content.ReadAsStringAsync(cancellationToken).ConfigureAwait(false);
            using var json = ParseJson(raw);
            if (!response.IsSuccessStatusCode)
                throw CreateApiException(response.StatusCode, json.RootElement);
            return json.RootElement.Clone();
        }
        catch (HttpRequestException ex)
        {
            throw new AqevynException("Could not reach the AQEVYN API.", ex);
        }
    }

    private static JsonDocument ParseJson(string raw)
    {
        if (string.IsNullOrWhiteSpace(raw)) return JsonDocument.Parse("{}");
        try { return JsonDocument.Parse(raw); }
        catch (JsonException) { return JsonDocument.Parse(JsonSerializer.Serialize(new { message = raw })); }
    }

    private static AqevynApiException CreateApiException(HttpStatusCode status, JsonElement body)
    {
        var message = "AQEVYN API request failed.";
        string? code = null;
        if (body.ValueKind == JsonValueKind.Object)
        {
            if (body.TryGetProperty("error", out var error) && error.ValueKind == JsonValueKind.String)
                message = error.GetString()!;
            else if (body.TryGetProperty("message", out var detail) && detail.ValueKind == JsonValueKind.String)
                message = detail.GetString()!;
            if (body.TryGetProperty("code", out var codeValue) && codeValue.ValueKind == JsonValueKind.String)
                code = codeValue.GetString();
        }
        return new AqevynApiException(message, (int)status, code);
    }

    private static long ReadJwtExpiry(string token)
    {
        try
        {
            var parts = token.Split('.');
            if (parts.Length < 2) return 0;
            var payload = parts[1].Replace('-', '+').Replace('_', '/');
            payload = payload.PadRight(payload.Length + ((4 - payload.Length % 4) % 4), '=');
            using var json = JsonDocument.Parse(Convert.FromBase64String(payload));
            return json.RootElement.TryGetProperty("exp", out var exp) && exp.TryGetInt64(out var value) ? value : 0;
        }
        catch { return 0; }
    }
    
    public void Dispose()
    {
        if (_ownsHttp) _http.Dispose();
        _tokenLock.Dispose();
    }
}

public class AqevynException : Exception
{
    public AqevynException(string message) : base(message) { }
    public AqevynException(string message, Exception innerException) : base(message, innerException) { }
}

public sealed class AqevynApiException : AqevynException
{
    public int StatusCode { get; }
    public string? Code { get; }

    public AqevynApiException(string message, int statusCode, string? code) : base(message)
    {
        StatusCode = statusCode;
        Code = code;
    }
}
