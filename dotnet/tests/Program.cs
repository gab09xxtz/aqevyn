using System.Net;
using System.Text;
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

Console.WriteLine("All AQEVYN .NET smoke tests passed.");

sealed class StubHandler(Func<HttpRequestMessage, Task<HttpResponseMessage>> send) : HttpMessageHandler
{
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => send(request);
}
