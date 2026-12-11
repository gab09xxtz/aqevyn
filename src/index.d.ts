export interface AqevynOptions {
  /** Base URL of the AQEVYN API Worker, without a trailing slash. */
  apiUrl: string;
  /** AQEVYN game slug registered by the developer. */
  gameSlug: string;
  /** Returns a short-lived player access token supplied by the game/launcher integration. */
  getAccessToken: () => string | Promise<string>;
  /** Optional fetch-compatible implementation. Defaults to globalThis.fetch. */
  fetch?: typeof fetch;
}

export class AqevynError extends Error {}

export class AqevynApiError extends AqevynError {
  status?: number;
  code?: string;
  details?: unknown;
}

export class Aqevyn {
  constructor(options: AqevynOptions);
  getGameAchievements(): Promise<unknown>;
  getPlayerAchievements(): Promise<unknown>;
  unlock(achievementId: string, metadata?: Record<string, unknown>): Promise<unknown>;
  setProgress(achievementId: string, progress: number, metadata?: Record<string, unknown>): Promise<unknown>;
}

/** Create an SDK client from the short-lived environment token injected by AQEVYN Launcher. */
export function createAqevynFromLauncherEnvironment(options?: {
  environment?: Record<string, string | undefined>;
  apiUrl?: string;
  gameSlug?: string;
  getAccessToken?: () => string | Promise<string>;
  fetch?: typeof fetch;
}): Aqevyn;
