using System.Net;
using System.Text;
using System.Text.Json;
using AQEVYN;

static string Token(long expiry)
{
    static string B64(string value) => Convert.ToBase64String(Encoding.UTF8.GetBytes(value)).TrimEnd('=').Replace('+', '-').Replace('/', '_');
    return B64("{\"alg\":\"HS256\"}") + "." + B64($"{{\"sub\":\"player\",\"exp\":{expiry}}}") + ".signature";
}

static void Check(bool condition, string message)
{
    if (!condition) throw new Exception("FAIL: " + message);
    Console.WriteLine("PASS: " + message);
}

var initial = Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 30);
var renewed = Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 900);
var refreshCount = 0;
var apiCount = 0;
var handler = new StubHandler(async request =>
{
    if (request.RequestUri!.AbsolutePath.EndsWith("/achievement-token/refresh"))
    {
        Interlocked.Increment(ref refreshCount);
        await Task.Delay(30);
        return new HttpResponseMessage(HttpStatusCode.OK)
        {
            Content = new StringContent($"{{\"accessToken\":\"{renewed}\"}}", Encoding.UTF8, "application/json")
        };
    }

    Interlocked.Increment(ref apiCount);
    return new HttpResponseMessage(HttpStatusCode.OK)
    {
        Content = new StringContent("{\"achievements\":[]}", Encoding.UTF8, "application/json")
    };
});

using (var http = new HttpClient(handler))
using (var client = new AqevynClient("https://api.example.test", "demo-game", initial, http))
{
    await Task.WhenAll(client.GetGameAchievementsAsync(), client.GetPlayerAchievementsAsync());
    Check(refreshCount == 1, "concurrent requests share one token refresh");
    Check(apiCount == 2, "both concurrent API requests complete");
}

var invalidRejected = false;
try
{
    using var invalidHttp = new HttpClient(new StubHandler(_ =>
        Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK))));
    using var invalid = new AqevynClient("https://api.example.test", "demo-game", "not-a-jwt", invalidHttp);
    await invalid.GetGameAchievementsAsync();
}
catch (AqevynException) { invalidRejected = true; }
Check(invalidRejected, "malformed access tokens are rejected");

string? capturedUnlockBody = null;
using (var metadataHttp = new HttpClient(new StubHandler(request =>
{
    capturedUnlockBody = request.Content?.ReadAsStringAsync().GetAwaiter().GetResult();
    return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK)
    {
        Content = new StringContent("{\"unlocked\":true}", Encoding.UTF8, "application/json")
    });
})))
using (var metadataClient = new AqevynClient("https://api.example.test", "demo-game",
    Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 900), metadataHttp))
{
    await metadataClient.UnlockAsync("first_win", new Dictionary<string, string> { ["source"] = "test" });
    using var parsed = JsonDocument.Parse(capturedUnlockBody!);
    Check(parsed.RootElement.GetProperty("metadata").GetProperty("source").GetString() == "test",
        "unlock sends optional metadata");
}

var retryCount = 0;
using (var retryHttp = new HttpClient(new StubHandler(_ =>
{
    retryCount++;
    if (retryCount < 3)
        return Task.FromResult(new HttpResponseMessage(HttpStatusCode.ServiceUnavailable)
        {
            Content = new StringContent("{\"error\":\"Unavailable\"}", Encoding.UTF8, "application/json")
        });
    return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK)
    {
        Content = new StringContent("{\"achievements\":[]}", Encoding.UTF8, "application/json")
    });
})))
using (var retryClient = new AqevynClient("https://api.example.test", "demo-game",
    Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 900), retryHttp,
    new AqevynOptions { RetryDelay = TimeSpan.FromMilliseconds(1), MaxRetries = 2 }))
{
    await retryClient.GetGameAchievementsAsync();
    Check(retryCount == 3, "transient server errors are retried");
}

var online = false;
var flushedCount = 0;
using (var queueHttp = new HttpClient(new StubHandler(_ =>
{
    if (!online) throw new HttpRequestException("offline");
    flushedCount++;
    return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK)
    {
        Content = new StringContent("{\"unlocked\":true}", Encoding.UTF8, "application/json")
    });
})))
using (var queueClient = new AqevynClient("https://api.example.test", "demo-game",
    Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 900), queueHttp,
    new AqevynOptions { MaxRetries = 0, QueueOnNetworkFailure = true }))
{
    using var queued = await queueClient.UnlockAsync("first_win");
    Check(queued.RootElement.GetProperty("queued").GetBoolean(), "unlock is queued on network failure");
    Check(queueClient.PendingCount == 1, "queued operation is counted");
    online = true;
    var flushed = await queueClient.FlushPendingAsync();
    Check(flushed.Sent == 1 && flushed.Remaining == 0 && flushedCount == 1, "queued operation is replayed");
}


var unauthorizedApiCalls = 0;
var unauthorizedRefreshCalls = 0;
var oldToken = Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 900);
var freshToken = Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 1800);
using (var authHttp = new HttpClient(new StubHandler(request =>
{
    if (request.RequestUri!.AbsolutePath.EndsWith("/achievement-token/refresh"))
    {
        unauthorizedRefreshCalls++;
        return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK)
        {
            Content = new StringContent($"{{\"accessToken\":\"{freshToken}\"}}", Encoding.UTF8, "application/json")
        });
    }

    unauthorizedApiCalls++;
    return Task.FromResult(unauthorizedApiCalls == 1
        ? new HttpResponseMessage(HttpStatusCode.Unauthorized)
          { Content = new StringContent("{\"error\":\"expired\"}", Encoding.UTF8, "application/json") }
        : new HttpResponseMessage(HttpStatusCode.OK)
          { Content = new StringContent("{\"ok\":true}", Encoding.UTF8, "application/json") });
})))
using (var authClient = new AqevynClient("https://api.example.test", "demo-game", oldToken, authHttp))
{
    JsonElement result = await authClient.GetGameAchievementsAsync();
    Check(result.GetProperty("ok").GetBoolean(), "401 triggers one token refresh and one request retry");
    Check(unauthorizedRefreshCalls == 1 && unauthorizedApiCalls == 2,
        "401 refresh is performed exactly once");
}

var insecureUrlRejected = false;
try
{
    using var insecure = new AqevynClient("http://api.example.test", "demo-game",
        Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 900));
}
catch (ArgumentException) { insecureUrlRejected = true; }
Check(insecureUrlRejected, "non-loopback HTTP API URLs are rejected");

var invalidProgressRejected = false;
try
{
    using var validationHttp = new HttpClient(new StubHandler(_ =>
        Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK))));
    using var validationClient = new AqevynClient("https://api.example.test", "demo-game",
        Token(DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 900), validationHttp);
    await validationClient.SetProgressAsync("collector", double.NaN);
}
catch (ArgumentOutOfRangeException) { invalidProgressRejected = true; }
Check(invalidProgressRejected, "non-finite progress values are rejected");

Console.WriteLine("All AQEVYN .NET smoke tests passed.");

sealed class StubHandler(Func<HttpRequestMessage, Task<HttpResponseMessage>> send) : HttpMessageHandler
{
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => send(request);
}
