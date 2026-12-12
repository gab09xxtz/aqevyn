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

const DEFAULT_HEADERS = {
  accept: "application/json",
  "content-type": "application/json"
};

export class Aqevyn {
  constructor({
    apiUrl,
    gameSlug,
    getAccessToken,
    fetch: fetchImplementation = globalThis.fetch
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

    this.apiUrl = apiUrl.replace(/\/+$/, "");
    this.gameSlug = gameSlug;
    this.getAccessToken = getAccessToken;
    this.fetch = fetchImplementation;
    this.cachedAccessToken = null;
    this.cachedAccessTokenExpiresAt = 0;
    this.refreshPromise = null;
  }

  async getGameAchievements() {
    return this.request(`/api/games/${encodeURIComponent(this.gameSlug)}/achievements`);
  }

  async getPlayerAchievements() {
    const query = new URLSearchParams({ game_slug: this.gameSlug });
    return this.request(`/api/players/me/achievements?${query.toString()}`);
  }

  async unlock(achievementId, metadata) {
    this.assertAchievementId(achievementId);
    return this.request("/api/achievements/unlock", {
      method: "POST",
      body: {
        game_slug: this.gameSlug,
        achievement_id: achievementId,
        ...(metadata === undefined ? {} : { metadata })
      }
    });
  }

  async setProgress(achievementId, progress, metadata) {
    this.assertAchievementId(achievementId);
    if (!Number.isFinite(progress) || progress < 0) {
      throw new AqevynError("progress must be a finite number greater than or equal to zero.");
    }

    return this.request("/api/achievements/progress", {
      method: "POST",
      body: {
        game_slug: this.gameSlug,
        achievement_id: achievementId,
        progress,
        ...(metadata === undefined ? {} : { metadata })
      }
    });
  }

  assertAchievementId(achievementId) {
    if (typeof achievementId !== "string" || achievementId.trim().length === 0) {
      throw new AqevynError("achievementId must be a non-empty string.");
    }
  }

  async resolveAccessToken() {
    if (!this.cachedAccessToken) {
      const initialToken = await this.getAccessToken();
      if (typeof initialToken !== "string" || initialToken.length === 0) {
        throw new AqevynError("No AQEVYN access token is available.");
      }
      const expiry = readJwtExpiry(initialToken);
      if (!expiry) return initialToken;
      this.cachedAccessToken = initialToken;
      this.cachedAccessTokenExpiresAt = expiry;
    }

    if (this.cachedAccessTokenExpiresAt <= Math.floor(Date.now() / 1000) + 120) {
      if (!this.refreshPromise) {
        this.refreshPromise = (async () => {
          let response;
          try {
            response = await this.fetch(
              `${this.apiUrl}/api/games/${encodeURIComponent(this.gameSlug)}/achievement-token/refresh`,
              {
                method: "POST",
                headers: { ...DEFAULT_HEADERS, authorization: `Bearer ${this.cachedAccessToken}` },
                body: "{}"
              }
            );
          } catch (cause) {
            throw new AqevynError("Could not refresh the AQEVYN game session.", { cause });
          }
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
          if (!expiry) throw new AqevynError("AQEVYN returned an invalid refreshed game token.");
          this.cachedAccessToken = data.accessToken;
          this.cachedAccessTokenExpiresAt = expiry;
          return data.accessToken;
        })();
      }
      try {
        await this.refreshPromise;
      } finally {
        this.refreshPromise = null;
      }
    }
    return this.cachedAccessToken;
  }

  async request(path, { method = "GET", body } = {}) {
    const token = await this.resolveAccessToken();

    let response;
    try {
      response = await this.fetch(`${this.apiUrl}${path}`, {
        method,
        headers: {
          ...DEFAULT_HEADERS,
          authorization: `Bearer ${token}`
        },
        ...(body === undefined ? {} : { body: JSON.stringify(body) })
      });
    } catch (cause) {
      throw new AqevynError("Could not reach the AQEVYN API.", { cause });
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
      throw new AqevynApiError(
        data?.error || data?.message || `AQEVYN API request failed with status ${response.status}.`,
        {
          status: response.status,
          code: data?.code,
          details: data?.details
        }
      );
    }

    return data;
  }
}

export function createAqevynFromLauncherEnvironment({
  environment = globalThis.process?.env,
  ...overrides
} = {}) {
  if (!environment || typeof environment !== "object") {
    throw new AqevynError("AQEVYN Launcher environment variables are not available.");
  }
  const token = environment.AQEVYN_ACHIEVEMENT_TOKEN;
  return new Aqevyn({
    apiUrl: overrides.apiUrl || environment.AQEVYN_API_URL,
    gameSlug: overrides.gameSlug || environment.AQEVYN_GAME_SLUG,
    ...overrides,
    getAccessToken: overrides.getAccessToken || (() => token)
  });
}
