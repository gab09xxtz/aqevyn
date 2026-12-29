using System.Net;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;

namespace AQEVYN;

/// <summary>Options for retry and offline queue behavior.</summary>
public sealed class AqevynOptions
{
    /// <summary>Retries after a network error, HTTP 429 or HTTP 5xx. Default: 2.</summary>
    public int MaxRetries { get; set; } = 2;

    /// <summary>Base delay between retries. It doubles on each attempt. Default: 300 ms.</summary>
    public TimeSpan RetryDelay { get; set; } = TimeSpan.FromMilliseconds(300);

    /// <summary>Queue unlock and progress writes when the API is unreachable or returns 5xx.</summary>
    public bool QueueOnNetworkFailure { get; set; }
}

/// <summary>Result of replaying the pending write queue.</summary>
public sealed record AqevynFlushResult(int Sent, int Remaining);

/// <summary>Client for AQEVYN game achievements. Requires the short-lived token injected by AQEVYN Launcher.</summary>
public sealed class AqevynClient : IDisposable
{
    private static readonly JsonElement QueuedResponse =
        JsonDocument.Parse("{\"queued\":true}").RootElement.Clone();

    private readonly HttpClient _http;
    private readonly bool _ownsHttp;
    private readonly string _apiUrl;
    private readonly string _gameSlug;
    private readonly AqevynOptions _options;
    private readonly SemaphoreSlim _tokenLock = new(1, 1);
    private readonly object _queueLock = new();
    private readonly List<PendingOperation> _pending = new();
    private string? _accessToken;
    private long _tokenExpiresAt;

    private sealed record PendingOperation(string Path, string PayloadJson);

    public AqevynClient(
        string apiUrl,
        string gameSlug,
        string accessToken,
        HttpClient? httpClient = null,
        AqevynOptions? options = null)
    {
        if (!Uri.TryCreate(apiUrl, UriKind.Absolute, out var uri) ||
            (uri.Scheme != Uri.UriSchemeHttps && uri.Scheme != Uri.UriSchemeHttp))
            throw new ArgumentException("A valid HTTP(S) apiUrl is required.", nameof(apiUrl));
        if (string.IsNullOrWhiteSpace(gameSlug)) throw new ArgumentException("gameSlug is required.", nameof(gameSlug));
        if (string.IsNullOrWhiteSpace(accessToken)) throw new ArgumentException("accessToken is required.", nameof(accessToken));

        _options = options ?? new AqevynOptions();
        if (_options.MaxRetries < 0)
            throw new ArgumentOutOfRangeException(nameof(options), "MaxRetries must be greater than or equal to zero.");
        if (_options.RetryDelay < TimeSpan.Zero)
            throw new ArgumentOutOfRangeException(nameof(options), "RetryDelay must be greater than or equal to zero.");

        _apiUrl = apiUrl.TrimEnd('/');
        _gameSlug = gameSlug;
        _accessToken = accessToken;
        _tokenExpiresAt = ReadJwtExpiry(accessToken);
        _http = httpClient ?? new HttpClient();
        _ownsHttp = httpClient is null;
    }

    public static AqevynClient CreateFromLauncherEnvironment(HttpClient? httpClient = null, AqevynOptions? options = null)
    {
        var apiUrl = Environment.GetEnvironmentVariable("AQEVYN_API_URL");
        var gameSlug = Environment.GetEnvironmentVariable("AQEVYN_GAME_SLUG");
        var token = Environment.GetEnvironmentVariable("AQEVYN_ACHIEVEMENT_TOKEN");
        if (string.IsNullOrWhiteSpace(apiUrl) || string.IsNullOrWhiteSpace(gameSlug) || string.IsNullOrWhiteSpace(token))
            throw new AqevynException("AQEVYN Launcher environment is missing. Start the game from AQEVYN Launcher.");
        return new AqevynClient(apiUrl, gameSlug, token, httpClient, options);
    }

    /// <summary>Number of write operations waiting in the offline queue.</summary>
    public int PendingCount
    {
        get
        {
            lock (_queueLock) return _pending.Count;
        }
    }

    public Task<JsonElement> GetGameAchievementsAsync(CancellationToken cancellationToken = default) =>
        SendAsync($"/api/games/{Uri.EscapeDataString(_gameSlug)}/achievements", HttpMethod.Get, null, cancellationToken);

    public Task<JsonElement> GetPlayerAchievementsAsync(CancellationToken cancellationToken = default) =>
        SendAsync($"/api/players/me/achievements?game_slug={Uri.EscapeDataString(_gameSlug)}", HttpMethod.Get, null, cancellationToken);

    public Task<JsonElement> UnlockAsync(string achievementId, CancellationToken cancellationToken = default) =>
        UnlockAsync(achievementId, null, cancellationToken);

    public Task<JsonElement> UnlockAsync(string achievementId, object? metadata, CancellationToken cancellationToken = default)
    {
        ValidateAchievementId(achievementId);
        var payload = new Dictionary<string, object?>
        {
            ["game_slug"] = _gameSlug,
            ["achievement_id"] = achievementId
        };
        if (metadata is not null) payload["metadata"] = metadata;
        return WriteAsync("/api/achievements/unlock", payload, cancellationToken);
    }

    public Task<JsonElement> SetProgressAsync(string achievementId, double progress, CancellationToken cancellationToken = default) =>
        SetProgressAsync(achievementId, progress, null, cancellationToken);

    public Task<JsonElement> SetProgressAsync(string achievementId, double progress, object? metadata, CancellationToken cancellationToken = default)
    {
        ValidateAchievementId(achievementId);
        if (!double.IsFinite(progress) || progress < 0)
            throw new ArgumentOutOfRangeException(nameof(progress), "Progress must be finite and greater than or equal to zero.");
        var payload = new Dictionary<string, object?>
        {
            ["game_slug"] = _gameSlug,
            ["achievement_id"] = achievementId,
            ["progress"] = progress
        };
        if (metadata is not null) payload["metadata"] = metadata;
        return WriteAsync("/api/achievements/progress", payload, cancellationToken);
    }

    /// <summary>Replay queued writes in order. Stops at the first failed operation and keeps the rest.</summary>
    public async Task<AqevynFlushResult> FlushPendingAsync(CancellationToken cancellationToken = default)
    {
        var sent = 0;
        while (true)
        {
            PendingOperation? operation;
            lock (_queueLock)
            {
                operation = _pending.Count > 0 ? _pending[0] : null;
            }
            if (operation is null) break;

            using var payload = JsonDocument.Parse(operation.PayloadJson);
            await SendAsync(operation.Path, HttpMethod.Post, payload.RootElement, cancellationToken).ConfigureAwait(false);

            lock (_queueLock)
            {
                if (_pending.Count > 0) _pending.RemoveAt(0);
            }
            sent++;
        }
        return new AqevynFlushResult(sent, PendingCount);
    }

    private static void ValidateAchievementId(string achievementId)
    {
        if (string.IsNullOrWhiteSpace(achievementId))
            throw new ArgumentException("achievementId must be a non-empty string.", nameof(achievementId));
    }

    private async Task<JsonElement> WriteAsync(string path, Dictionary<string, object?> payload, CancellationToken cancellationToken)
    {
        try
        {
            return await SendAsync(path, HttpMethod.Post, payload, cancellationToken).ConfigureAwait(false);
        }
        catch (Exception ex) when (_options.QueueOnNetworkFailure &&
            !cancellationToken.IsCancellationRequested && IsQueueableFailure(ex))
        {
            lock (_queueLock)
            {
                _pending.Add(new PendingOperation(path, JsonSerializer.Serialize(payload)));
            }
            return QueuedResponse;
        }
    }

    private static bool IsQueueableFailure(Exception ex)
    {
        if (ex is AqevynApiException api) return IsTransientStatus(api.StatusCode);
        if (ex is AqevynException aq)
            return aq.InnerException is HttpRequestException or TaskCanceledException;
        return false;
    }

    private static bool IsTransientStatus(int statusCode) =>
        statusCode == 429 || statusCode == 500 || statusCode == 502 || statusCode == 503 || statusCode == 504;

    private bool ShouldRetry(Exception ex, int attempt, CancellationToken cancellationToken)
    {
        if (cancellationToken.IsCancellationRequested || attempt >= _options.MaxRetries) return false;
        if (ex is AqevynApiException api) return IsTransientStatus(api.StatusCode);
        if (ex is AqevynException aq)
            return aq.InnerException is HttpRequestException or TaskCanceledException;
        return false;
    }

    private TimeSpan BackoffFor(int attempt)
    {
        var milliseconds = _options.RetryDelay.TotalMilliseconds * Math.Pow(2, attempt);
        return TimeSpan.FromMilliseconds(Math.Min(milliseconds, 30000));
    }

    private async Task<JsonElement> SendAsync(string path, HttpMethod method, object? payload, CancellationToken cancellationToken)
    {
        for (var attempt = 0; ; attempt++)
        {
            try
            {
                return await SendOnceAsync(path, method, payload, cancellationToken).ConfigureAwait(false);
            }
            catch (Exception ex) when (ShouldRetry(ex, attempt, cancellationToken))
            {
                await Task.Delay(BackoffFor(attempt), cancellationToken).ConfigureAwait(false);
            }
        }
    }

    private async Task<JsonElement> SendOnceAsync(string path, HttpMethod method, object? payload, CancellationToken cancellationToken)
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
        catch (TaskCanceledException ex) when (!cancellationToken.IsCancellationRequested)
        {
            throw new AqevynException("The AQEVYN API request timed out.", ex);
        }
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
        catch (TaskCanceledException ex) when (!cancellationToken.IsCancellationRequested)
        {
            throw new AqevynException("Timed out while refreshing the AQEVYN game session.", ex);
        }
        finally
        {
            _tokenLock.Release();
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
