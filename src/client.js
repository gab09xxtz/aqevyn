import { AqevynApiError, AqevynError } from "./errors.js";

function readJwtExpiry(token) {
  try {
    const payload = token.split(".")[1];
    if (!payload || typeof globalThis.atob !== "function") return 0;
    const normalized = payload.replace(/-/g, "+").replace(/_/g, "/");
    const decoded = globalThis.atob(normalized + "=".repeat((4 - normalized.length % 4) % 4));
    const value = JSON.parse(decoded);
    return Number.isFinite(value.exp) ? Number(value.exp) : 0;
  } catch {
    return 0;
  }
}

const REFRESH_WINDOW_SECONDS = 120;
const RETRYABLE_STATUS = new Set([429, 500, 502, 503, 504]);
const DEFAULT_TIMEOUT_MS = 15000;
const DEFAULT_MAX_RETRIES = 2;
const DEFAULT_RETRY_DELAY_MS = 300;
const MAX_RETRY_DELAY_MS = 30000;

const DEFAULT_HEADERS = {
  accept: "application/json",
  "content-type": "application/json"
};

function makeError(message, { cause, retryable = true } = {}) {
  const error = new AqevynError(message, cause === undefined ? {} : { cause });
  error.retryable = retryable;
  return error;
}

function abortedError() {
  return makeError("The AQEVYN request was aborted.", { retryable: false });
}

function wait(ms, signal) {
  return new Promise((resolve, reject) => {
    if (signal?.aborted) {
      reject(abortedError());
      return;
    }
    let timer;
    const onAbort = () => {
      clearTimeout(timer);
      reject(abortedError());
    };
    timer = setTimeout(() => {
      signal?.removeEventListener("abort", onAbort);
      resolve();
    }, ms);
    signal?.addEventListener("abort", onAbort, { once: true });
  });
}

function parseRetryAfterMs(response) {
  try {
    const value = response.headers?.get?.("retry-after");
    if (!value) return null;
    const seconds = Number(value);
    if (Number.isFinite(seconds) && seconds >= 0) return seconds * 1000;
    const date = Date.parse(value);
    if (Number.isFinite(date)) return Math.max(0, date - Date.now());
  } catch {
    // Ignore malformed headers.
  }
  return null;
}

function isQueueableFailure(error) {
  if (error instanceof AqevynApiError) return RETRYABLE_STATUS.has(error.status);
  if (error instanceof AqevynError) return error.retryable !== false;
  return false;
}

export class Aqevyn {
  constructor({
    apiUrl,
    gameSlug,
    getAccessToken,
    fetch: fetchImplementation = globalThis.fetch,
    timeoutMs = DEFAULT_TIMEOUT_MS,
    maxRetries = DEFAULT_MAX_RETRIES,
    retryDelayMs = DEFAULT_RETRY_DELAY_MS,
    queueOnNetworkFailure = false
  } = {}) {
    if (!apiUrl || typeof apiUrl !== "string") {
      throw new AqevynError("A valid apiUrl is required.");
    }
    if (!gameSlug || typeof gameSlug !== "string") {
      throw new AqevynError("A valid gameSlug is required.");
    }
    if (typeof getAccessToken !== "function") {
      throw new AqevynError("getAccessToken must be a function.");
    }
    if (typeof fetchImplementation !== "function") {
      throw new AqevynError("Fetch is not available. Use Node.js 18+ or provide a fetch implementation.");
    }
    if (!Number.isFinite(timeoutMs) || timeoutMs < 0) {
      throw new AqevynError("timeoutMs must be a finite number greater than or equal to zero.");
    }
    if (!Number.isInteger(maxRetries) || maxRetries < 0) {
      throw new AqevynError("maxRetries must be a non-negative integer.");
    }
    if (!Number.isFinite(retryDelayMs) || retryDelayMs < 0) {
      throw new AqevynError("retryDelayMs must be a finite number greater than or equal to zero.");
    }

    this.apiUrl = apiUrl.replace(/\/+$/, "");
    this.gameSlug = gameSlug;
    this.getAccessToken = getAccessToken;
    this.fetch = fetchImplementation;
    this.timeoutMs = timeoutMs;
    this.maxRetries = maxRetries;
    this.retryDelayMs = retryDelayMs;
    this.queueOnNetworkFailure = Boolean(queueOnNetworkFailure);
    this.pendingOperations = [];
    this.cachedAccessToken = null;
    this.cachedAccessTokenExpiresAt = 0;
    this.refreshPromise = null;
  }

  get pendingCount() {
    return this.pendingOperations.length;
  }

  async getGameAchievements(options = {}) {
    return this.request(`/api/games/${encodeURIComponent(this.gameSlug)}/achievements`, options);
  }

  async getPlayerAchievements(options = {}) {
    const query = new URLSearchParams({ game_slug: this.gameSlug });
    return this.request(`/api/players/me/achievements?${query.toString()}`, options);
  }

  async unlock(achievementId, metadata, options = {}) {
    this.assertAchievementId(achievementId);
    return this.writeRequest("/api/achievements/unlock", {
      game_slug: this.gameSlug,
      achievement_id: achievementId,
      ...(metadata === undefined ? {} : { metadata })
    }, options);
  }

  async setProgress(achievementId, progress, metadata, options = {}) {
    this.assertAchievementId(achievementId);
    if (!Number.isFinite(progress) || progress < 0) {
      throw new AqevynError("progress must be a finite number greater than or equal to zero.");
    }

    return this.writeRequest("/api/achievements/progress", {
      game_slug: this.gameSlug,
      achievement_id: achievementId,
      progress,
      ...(metadata === undefined ? {} : { metadata })
    }, options);
  }

  assertAchievementId(achievementId) {
    if (typeof achievementId !== "string" || achievementId.trim().length === 0) {
      throw new AqevynError("achievementId must be a non-empty string.");
    }
  }

  async resolveAccessToken(forceRefresh = false) {
    if (!this.cachedAccessToken) {
      const initialToken = await this.getAccessToken();
      if (typeof initialToken !== "string" || initialToken.length === 0) {
        throw makeError("No AQEVYN access token is available.", { retryable: false });
      }
      const expiry = readJwtExpiry(initialToken);
      if (!expiry) return initialToken;
      this.cachedAccessToken = initialToken;
      this.cachedAccessTokenExpiresAt = expiry;
    }

    if (forceRefresh || this.cachedAccessTokenExpiresAt <= Math.floor(Date.now() / 1000) + REFRESH_WINDOW_SECONDS) {
      await this.refreshAccessToken();
    }
    return this.cachedAccessToken;
  }

  refreshAccessToken() {
    if (!this.refreshPromise) {
      this.refreshPromise = this.performTokenRefresh().finally(() => {
        this.refreshPromise = null;
      });
    }
    return this.refreshPromise;
  }

  async performTokenRefresh() {
    const response = await this.fetchWithTimeout(
      `${this.apiUrl}/api/games/${encodeURIComponent(this.gameSlug)}/achievement-token/refresh`,
      {
        method: "POST",
        headers: { ...DEFAULT_HEADERS, authorization: `Bearer ${this.cachedAccessToken}` },
        body: "{}"
      }
    );
    const raw = await response.text();
    let data = null;
    try { data = raw ? JSON.parse(raw) : null; } catch { data = { message: raw }; }
    if (!response.ok || typeof data?.accessToken !== "string" || !data.accessToken) {
      throw new AqevynApiError(
        data?.error || data?.message || "The AQEVYN game session expired. Restart the game from AQEVYN Launcher.",
        { status: response.status, code: data?.code, details: data?.details }
      );
    }
    const expiry = readJwtExpiry(data.accessToken);
    if (!expiry) throw makeError("AQEVYN returned an invalid refreshed game token.", { retryable: false });
    this.cachedAccessToken = data.accessToken;
    this.cachedAccessTokenExpiresAt = expiry;
    return data.accessToken;
  }

  async fetchWithTimeout(url, init, signal) {
    if (signal?.aborted) throw abortedError();

    const controller = new AbortController();
    let timedOut = false;
    const timer = this.timeoutMs > 0
      ? setTimeout(() => {
          timedOut = true;
          controller.abort();
        }, this.timeoutMs)
      : null;
    const onAbort = () => controller.abort();
    signal?.addEventListener("abort", onAbort, { once: true });

    try {
      return await this.fetch(url, { ...init, signal: controller.signal });
    } catch (cause) {
      if (signal?.aborted) throw abortedError();
      if (timedOut) throw makeError(`The AQEVYN request timed out after ${this.timeoutMs} ms.`, { cause });
      if (cause instanceof AqevynError) throw cause;
      throw makeError("Could not reach the AQEVYN API.", { cause });
    } finally {
      if (timer) clearTimeout(timer);
      signal?.removeEventListener("abort", onAbort);
    }
  }

  async sendRequest(path, { method, body, token, signal }) {
    return this.fetchWithTimeout(`${this.apiUrl}${path}`, {
      method,
      headers: {
        ...DEFAULT_HEADERS,
        authorization: `Bearer ${token}`
      },
      ...(body === undefined ? {} : { body: JSON.stringify(body) })
    }, signal);
  }

  async attemptRequest(path, { method = "GET", body, signal }) {
    const token = await this.resolveAccessToken();
    let response = await this.sendRequest(path, { method, body, token, signal });

    if (response.status === 401 && this.cachedAccessToken) {
      // The cached game token was rejected before its expiry, for example after a key rotation.
      // Refresh it once and retry the request a single time.
      const previousToken = this.cachedAccessToken;
      await this.resolveAccessToken(true);
      if (this.cachedAccessToken !== previousToken) {
        response = await this.sendRequest(path, { method, body, token: this.cachedAccessToken, signal });
      }
    }

    const raw = await response.text();
    let data = null;
    if (raw) {
      try {
        data = JSON.parse(raw);
      } catch {
        data = { message: raw };
      }
    }

    if (!response.ok) {
      const error = new AqevynApiError(
        data?.error || data?.message || `AQEVYN API request failed with status ${response.status}.`,
        {
          status: response.status,
          code: data?.code,
          details: data?.details
        }
      );
      const retryAfterMs = parseRetryAfterMs(response);
      if (retryAfterMs !== null) error.retryAfterMs = retryAfterMs;
      throw error;
    }

    return data;
  }

  shouldRetry(error, attempt, signal) {
    if (signal?.aborted) return false;
    if (attempt >= this.maxRetries) return false;
    if (error instanceof AqevynApiError) return RETRYABLE_STATUS.has(error.status);
    if (error instanceof AqevynError) return error.retryable !== false;
    return false;
  }

  async request(path, { method = "GET", body, signal } = {}) {
    for (let attempt = 0; ; attempt++) {
      try {
        return await this.attemptRequest(path, { method, body, signal });
      } catch (error) {
        if (!this.shouldRetry(error, attempt, signal)) throw error;
        const backoff = Math.min(this.retryDelayMs * 2 ** attempt, MAX_RETRY_DELAY_MS);
        const delayMs = Math.min(Math.max(backoff, error.retryAfterMs || 0), MAX_RETRY_DELAY_MS);
        await wait(delayMs, signal);
      }
    }
  }

  async writeRequest(path, body, { signal } = {}) {
    try {
      return await this.request(path, { method: "POST", body, signal });
    } catch (error) {
      if (this.queueOnNetworkFailure && isQueueableFailure(error)) {
        this.pendingOperations.push({ path, body });
        return { queued: true };
      }
      throw error;
    }
  }

  async flushPending({ signal } = {}) {
    let sent = 0;
    while (this.pendingOperations.length > 0) {
      const operation = this.pendingOperations[0];
      await this.request(operation.path, { method: "POST", body: operation.body, signal });
      this.pendingOperations.shift();
      sent++;
    }
    return { sent, remaining: this.pendingOperations.length };
  }
}

export function createAqevynFromLauncherEnvironment({
  environment = globalThis.process?.env,
  apiUrl,
  gameSlug,
  getAccessToken,
  fetch: fetchImplementation,
  timeoutMs,
  maxRetries,
  retryDelayMs,
  queueOnNetworkFailure
} = {}) {
  if (!environment || typeof environment !== "object") {
    throw new AqevynError("AQEVYN Launcher environment variables are not available.");
  }
  const token = environment.AQEVYN_ACHIEVEMENT_TOKEN;
  return new Aqevyn({
    apiUrl: apiUrl || environment.AQEVYN_API_URL,
    gameSlug: gameSlug || environment.AQEVYN_GAME_SLUG,
    ...(fetchImplementation === undefined ? {} : { fetch: fetchImplementation }),
    ...(timeoutMs === undefined ? {} : { timeoutMs }),
    ...(maxRetries === undefined ? {} : { maxRetries }),
    ...(retryDelayMs === undefined ? {} : { retryDelayMs }),
    ...(queueOnNetworkFailure === undefined ? {} : { queueOnNetworkFailure }),
    getAccessToken: getAccessToken || (() => token)
  });
}
