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
        private delegate void RequestCallback(string response, string error, bool queueable);

        [Serializable] private sealed class UnlockPayload { public string game_slug; public string achievement_id; }
        [Serializable] private sealed class ProgressPayload { public string game_slug; public string achievement_id; public double progress; }
        [Serializable] private sealed class TokenResponse { public string accessToken; }
        [Serializable] private sealed class JwtPayload { public long exp; }
        [Serializable] private sealed class PendingOperation { public string path; public string body; }

        private string apiUrl, gameSlug, accessToken;
        private long tokenExpiresAt;
        private bool refreshInProgress;
        private bool flushInProgress;
        private readonly List<RequestCallback> refreshWaiters = new List<RequestCallback>();
        private readonly List<PendingOperation> pending = new List<PendingOperation>();

        /// <summary>Queue unlock and progress writes when the API is unreachable or returns 5xx.</summary>
        public bool QueueOnNetworkFailure;

        /// <summary>Number of write operations waiting in the offline queue.</summary>
        public int PendingCount { get { return pending.Count; } }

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
            StartCoroutine(AuthorizedRequest("/api/games/" + UnityWebRequest.EscapeURL(gameSlug) + "/achievements", "GET", null, false, onSuccess, onError));

        public void GetPlayerAchievements(Action<string> onSuccess, Action<string> onError = null) =>
            StartCoroutine(AuthorizedRequest("/api/players/me/achievements?game_slug=" + UnityWebRequest.EscapeURL(gameSlug), "GET", null, false, onSuccess, onError));

        public void Unlock(string achievementId, Action<string> onSuccess = null, Action<string> onError = null) =>
            Unlock(achievementId, null, onSuccess, onError);

        public void Unlock(string achievementId, Dictionary<string, string> metadata, Action<string> onSuccess = null, Action<string> onError = null)
        {
            if (string.IsNullOrWhiteSpace(achievementId)) { onError?.Invoke("achievementId must be a non-empty string."); return; }
            var payload = new UnlockPayload { game_slug = gameSlug, achievement_id = achievementId };
            string body = AttachMetadata(JsonUtility.ToJson(payload), metadata);
            StartCoroutine(AuthorizedRequest("/api/achievements/unlock", "POST", body, true, onSuccess, onError));
        }

        public void SetProgress(string achievementId, double progress, Action<string> onSuccess = null, Action<string> onError = null) =>
            SetProgress(achievementId, progress, null, onSuccess, onError);

        public void SetProgress(string achievementId, double progress, Dictionary<string, string> metadata, Action<string> onSuccess = null, Action<string> onError = null)
        {
            if (string.IsNullOrWhiteSpace(achievementId) || double.IsNaN(progress) || double.IsInfinity(progress) || progress < 0)
            { onError?.Invoke("achievementId and a finite non-negative progress value are required."); return; }
            var payload = new ProgressPayload { game_slug = gameSlug, achievement_id = achievementId, progress = progress };
            string body = AttachMetadata(JsonUtility.ToJson(payload), metadata);
            StartCoroutine(AuthorizedRequest("/api/achievements/progress", "POST", body, true, onSuccess, onError));
        }

        /// <summary>Replay queued writes in order. onSuccess receives {"sent":N,"remaining":M}.</summary>
        public void FlushPending(Action<string> onSuccess = null, Action<string> onError = null)
        {
            StartCoroutine(FlushPendingRoutine(onSuccess, onError));
        }

        private void OnDestroy()
        {
            // Pending coroutines and waiters cannot run after the client is destroyed.
            refreshWaiters.Clear();
            refreshInProgress = false;
            flushInProgress = false;
        }

        private IEnumerator FlushPendingRoutine(Action<string> onSuccess, Action<string> onError)
        {
            if (flushInProgress)
            {
                onError?.Invoke("An AQEVYN queue flush is already running.");
                yield break;
            }
            flushInProgress = true;
            int sent = 0;
            string failure = null;
            while (pending.Count > 0)
            {
                PendingOperation next = pending[0];
                string error = null;
                yield return StartCoroutine(AuthorizedRequestRaw(next.path, "POST", next.body, (value, err, queueable) => { error = err; }));
                if (error != null)
                {
                    failure = error;
                    break;
                }
                pending.RemoveAt(0);
                sent++;
            }
            flushInProgress = false;
            if (failure != null) onError?.Invoke(failure);
            else onSuccess?.Invoke("{\"sent\":" + sent + ",\"remaining\":" + pending.Count + "}");
        }

        private IEnumerator AuthorizedRequest(string path, string method, string body, bool isWrite, Action<string> onSuccess, Action<string> onError)
        {
            yield return StartCoroutine(AuthorizedRequestRaw(path, method, body, (response, error, queueable) =>
            {
                if (error == null)
                {
                    onSuccess?.Invoke(response);
                    return;
                }
                if (isWrite && QueueOnNetworkFailure && queueable)
                {
                    pending.Add(new PendingOperation { path = path, body = body });
                    onSuccess?.Invoke("{\"queued\":true}");
                    return;
                }
                onError?.Invoke(error);
            }));
        }

        private IEnumerator AuthorizedRequestRaw(string path, string method, string body, RequestCallback completed)
        {
            string token = null, tokenError = null;
            bool tokenQueueable = false;
            yield return StartCoroutine(ResolveAccessToken((value, error, queueable) =>
            {
                token = value;
                tokenError = error;
                tokenQueueable = queueable;
            }));
            if (string.IsNullOrEmpty(token))
            {
                completed(null, tokenError ?? "AQEVYN access token is unavailable.", tokenQueueable);
                yield break;
            }
            yield return StartCoroutine(Send(path, method, body, token, completed));
        }

        private IEnumerator ResolveAccessToken(RequestCallback completed)
        {
            if (string.IsNullOrEmpty(accessToken)) { completed(null, "AQEVYN access token is unavailable.", false); yield break; }
            if (tokenExpiresAt == 0 || tokenExpiresAt > DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 120)
            { completed(accessToken, null, false); yield break; }

            refreshWaiters.Add(completed);
            if (refreshInProgress) yield break;
            refreshInProgress = true;

            string response = null, error = null;
            bool refreshQueueable = false;
            yield return StartCoroutine(Send("/api/games/" + UnityWebRequest.EscapeURL(gameSlug) + "/achievement-token/refresh", "POST", "{}", accessToken,
                (value, failure, queueable) => { response = value; error = failure; refreshQueueable = queueable; }));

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
            var waiters = new List<RequestCallback>(refreshWaiters);
            refreshWaiters.Clear();
            foreach (var waiter in waiters)
            {
                if (waiter == null) continue;
                try { waiter(resultToken, error, error == null ? false : refreshQueueable); }
                catch (Exception exception) { Debug.LogException(exception); }
            }
        }

        private IEnumerator Send(string path, string method, string body, string token, RequestCallback completed)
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
                {
                    long code = request.responseCode;
                    bool queueable = code == 0 || code == 429 || code >= 500;
                    string message = code == 0
                        ? "Could not reach the AQEVYN API: " + request.error
                        : "AQEVYN API error (" + code + "): " + (string.IsNullOrEmpty(response) ? request.error : response);
                    completed(null, message, queueable);
                }
                else completed(response, null, false);
            }
        }

        internal static long ReadJwtExpiry(string token)
        {
            try
            {
                if (string.IsNullOrEmpty(token)) return 0;
                string[] parts = token.Split('.');
                if (parts.Length < 2) return 0;
                string payload = parts[1].Replace('-', '+').Replace('_', '/');
                payload = payload.PadRight(payload.Length + ((4 - payload.Length % 4) % 4), '=');
                string json = Encoding.UTF8.GetString(Convert.FromBase64String(payload));
                return JsonUtility.FromJson<JwtPayload>(json).exp;
            }
            catch { return 0; }
        }

        internal static string AttachMetadata(string baseJson, Dictionary<string, string> metadata)
        {
            string serialized = SerializeMetadata(metadata);
            if (string.IsNullOrEmpty(serialized)) return baseJson;
            int end = baseJson.LastIndexOf('}');
            if (end < 0) return baseJson;
            return baseJson.Substring(0, end) + ",\"metadata\":" + serialized + "}";
        }

        internal static string SerializeMetadata(Dictionary<string, string> metadata)
        {
            if (metadata == null || metadata.Count == 0) return null;
            var builder = new StringBuilder();
            builder.Append('{');
            bool first = true;
            foreach (var pair in metadata)
            {
                if (string.IsNullOrEmpty(pair.Key)) continue;
                if (!first) builder.Append(',');
                first = false;
                builder.Append('"').Append(EscapeJsonString(pair.Key)).Append("\":");
                if (pair.Value == null) builder.Append("null");
                else builder.Append('"').Append(EscapeJsonString(pair.Value)).Append('"');
            }
            if (first) return null;
            builder.Append('}');
            return builder.ToString();
        }

        internal static string EscapeJsonString(string value)
        {
            var builder = new StringBuilder(value.Length + 8);
            foreach (char c in value)
            {
                switch (c)
                {
                    case '"': builder.Append("\\\""); break;
                    case '\\': builder.Append("\\\\"); break;
                    case '\b': builder.Append("\\b"); break;
                    case '\f': builder.Append("\\f"); break;
                    case '\n': builder.Append("\\n"); break;
                    case '\r': builder.Append("\\r"); break;
                    case '\t': builder.Append("\\t"); break;
                    default:
                        if (c < 0x20) builder.Append("\\u").Append(((int)c).ToString("x4"));
                        else builder.Append(c);
                        break;
                }
            }
            return builder.ToString();
        }
    }
}
