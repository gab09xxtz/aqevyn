using System;
using System.Collections;
using System.Collections.Generic;
using System.Text;
using UnityEngine;
using UnityEngine.Networking;

namespace AQEVYN
{
    /// <summary>AQEVYN achievements client for Unity.</summary>
    public sealed class AqevynClient : MonoBehaviour
    {
        private string apiUrl, gameSlug, accessToken;
        private long tokenExpiresAt;
        private bool refreshInProgress;
        private readonly List<Action<string, string>> refreshWaiters = new List<Action<string, string>>();

        [Serializable] private sealed class UnlockPayload { public string game_slug; public string achievement_id; }
        [Serializable] private sealed class ProgressPayload { public string game_slug; public string achievement_id; public double progress; }
        [Serializable] private sealed class TokenResponse { public string accessToken; }
        [Serializable] private sealed class JwtPayload { public long exp; }

        public static AqevynClient CreateFromLauncherEnvironment()
        {
            string url = Environment.GetEnvironmentVariable("AQEVYN_API_URL");
            string slug = Environment.GetEnvironmentVariable("AQEVYN_GAME_SLUG");
            string token = Environment.GetEnvironmentVariable("AQEVYN_ACHIEVEMENT_TOKEN");
            if (string.IsNullOrWhiteSpace(url) || string.IsNullOrWhiteSpace(slug) || string.IsNullOrWhiteSpace(token))
                throw new InvalidOperationException("AQEVYN Launcher environment is missing. Start this game from AQEVYN Launcher.");
            var host = new GameObject("AQEVYN SDK");
            DontDestroyOnLoad(host);
            var client = host.AddComponent<AqevynClient>();
            client.Configure(url, slug, token);
            return client;
        }

        public void Configure(string url, string slug, string token)
        {
            if (string.IsNullOrWhiteSpace(url) || string.IsNullOrWhiteSpace(slug) || string.IsNullOrWhiteSpace(token))
                throw new ArgumentException("apiUrl, gameSlug and accessToken are required.");
            apiUrl = url.TrimEnd('/');
            gameSlug = slug;
            accessToken = token;
            tokenExpiresAt = ReadJwtExpiry(token);
        }

        public void GetGameAchievements(Action<string> onSuccess, Action<string> onError = null) =>
            StartCoroutine(AuthorizedRequest("/api/games/" + UnityWebRequest.EscapeURL(gameSlug) + "/achievements", "GET", null, onSuccess, onError));

        public void GetPlayerAchievements(Action<string> onSuccess, Action<string> onError = null) =>
            StartCoroutine(AuthorizedRequest("/api/players/me/achievements?game_slug=" + UnityWebRequest.EscapeURL(gameSlug), "GET", null, onSuccess, onError));

        public void Unlock(string achievementId, Action<string> onSuccess = null, Action<string> onError = null)
        {
            if (string.IsNullOrWhiteSpace(achievementId)) { onError?.Invoke("achievementId must be a non-empty string."); return; }
            var payload = new UnlockPayload { game_slug = gameSlug, achievement_id = achievementId };
            StartCoroutine(AuthorizedRequest("/api/achievements/unlock", "POST", JsonUtility.ToJson(payload), onSuccess, onError));
        }

        public void SetProgress(string achievementId, double progress, Action<string> onSuccess = null, Action<string> onError = null)
        {
            if (string.IsNullOrWhiteSpace(achievementId) || double.IsNaN(progress) || double.IsInfinity(progress) || progress < 0)
            { onError?.Invoke("achievementId and a finite non-negative progress value are required."); return; }
            var payload = new ProgressPayload { game_slug = gameSlug, achievement_id = achievementId, progress = progress };
            StartCoroutine(AuthorizedRequest("/api/achievements/progress", "POST", JsonUtility.ToJson(payload), onSuccess, onError));
        }

        private IEnumerator AuthorizedRequest(string path, string method, string body, Action<string> onSuccess, Action<string> onError)
        {
            string token = null, tokenError = null;
            yield return StartCoroutine(ResolveAccessToken((value, error) => { token = value; tokenError = error; }));
            if (string.IsNullOrEmpty(token)) { onError?.Invoke(tokenError ?? "AQEVYN access token is unavailable."); yield break; }
            string response = null, requestError = null;
            yield return StartCoroutine(Send(path, method, body, token, (value, error) => { response = value; requestError = error; }));
            if (requestError != null) onError?.Invoke(requestError);
            else onSuccess?.Invoke(response);
        }

        private IEnumerator ResolveAccessToken(Action<string, string> completed)
        {
            if (string.IsNullOrEmpty(accessToken)) { completed(null, "AQEVYN access token is unavailable."); yield break; }
            if (tokenExpiresAt == 0 || tokenExpiresAt > DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 120)
            { completed(accessToken, null); yield break; }

            refreshWaiters.Add(completed);
            if (refreshInProgress) yield break;
            refreshInProgress = true;

            string response = null, error = null;
            yield return StartCoroutine(Send("/api/games/" + UnityWebRequest.EscapeURL(gameSlug) + "/achievement-token/refresh", "POST", "{}", accessToken,
                (value, failure) => { response = value; error = failure; }));

            string resultToken = null;
            if (error == null)
            {
                string renewed = null;
                try { renewed = JsonUtility.FromJson<TokenResponse>(response)?.accessToken; } catch { }
                long expiry = ReadJwtExpiry(renewed);
                if (string.IsNullOrEmpty(renewed) || expiry == 0) error = "AQEVYN returned an invalid refreshed game token.";
                else
                {
                    accessToken = renewed;
                    tokenExpiresAt = expiry;
                    resultToken = accessToken;
                }
            }

            refreshInProgress = false;
            var waiters = new List<Action<string, string>>(refreshWaiters);
            refreshWaiters.Clear();
            foreach (var waiter in waiters) waiter?.Invoke(resultToken, error);
        }

        private IEnumerator Send(string path, string method, string body, string token, Action<string, string> completed)
        {
            using (var request = new UnityWebRequest(apiUrl + path, method))
            {
                request.downloadHandler = new DownloadHandlerBuffer();
                if (body != null)
                {
                    request.uploadHandler = new UploadHandlerRaw(Encoding.UTF8.GetBytes(body));
                    request.SetRequestHeader("Content-Type", "application/json");
                }
                request.SetRequestHeader("Accept", "application/json");
                request.SetRequestHeader("Authorization", "Bearer " + token);
                yield return request.SendWebRequest();
                string response = request.downloadHandler != null ? request.downloadHandler.text : "";
                if (request.result != UnityWebRequest.Result.Success || request.responseCode < 200 || request.responseCode >= 300)
                    completed(null, "AQEVYN API error (" + request.responseCode + "): " + (string.IsNullOrEmpty(response) ? request.error : response));
                else completed(response, null);
            }
        }

        private static long ReadJwtExpiry(string token)
        {
            try
            {
                string[] parts = token.Split('.');
                if (parts.Length < 2) return 0;
                string payload = parts[1].Replace('-', '+').Replace('_', '/');
                payload = payload.PadRight(payload.Length + ((4 - payload.Length % 4) % 4), '=');
                string json = Encoding.UTF8.GetString(Convert.FromBase64String(payload));
                return JsonUtility.FromJson<JwtPayload>(json).exp;
            }
            catch { return 0; }
        }
    }
}