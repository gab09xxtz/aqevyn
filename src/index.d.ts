export interface AchievementDefinition {
  id: string;
  name?: string;
  description?: string;
  target?: number;
  hidden?: boolean;
  [key: string]: unknown;
}

export interface PlayerAchievement {
  id: string;
  progress?: number;
  unlocked?: boolean;
  unlocked_at?: string | null;
  target?: number;
  [key: string]: unknown;
}

export interface GameAchievementsResponse {
  game_slug?: string;
  achievements: AchievementDefinition[];
  [key: string]: unknown;
}

export interface PlayerAchievementsResponse {
  game_slug?: string;
  achievements: PlayerAchievement[];
  [key: string]: unknown;
}

export interface UnlockResponse {
  achievement_id?: string;
  unlocked?: boolean;
  progress?: number;
  target?: number;
  queued?: boolean;
  [key: string]: unknown;
}

export interface ProgressResponse {
  achievement_id?: string;
  progress?: number;
  unlocked?: boolean;
  target?: number;
  queued?: boolean;
  [key: string]: unknown;
}

export interface FlushResult {
  sent: number;
  remaining: number;
}

export interface AqevynRequestOptions {
  /** Abort this request when the signal fires. */
  signal?: AbortSignal;
}

export interface AqevynOptions {
  /** Base URL of the AQEVYN API Worker, without a trailing slash. */
  apiUrl: string;
  /** AQEVYN game slug registered by the developer. */
  gameSlug: string;
  /** Returns a short-lived player access token supplied by the game/launcher integration. */
  getAccessToken: () => string | Promise<string>;
  /** Optional fetch-compatible implementation. Defaults to globalThis.fetch. */
  fetch?: typeof fetch;
  /** Per-request timeout in milliseconds. Use 0 to disable. Default: 15000. */
  timeoutMs?: number;
  /** Maximum retries after a network error, HTTP 429 or HTTP 5xx. Default: 2. */
  maxRetries?: number;
  /** Base delay between retries in milliseconds. It doubles on each attempt. Default: 300. */
  retryDelayMs?: number;
  /** Queue unlock and progress writes when the API is unreachable or returns 5xx. Default: false. */
  queueOnNetworkFailure?: boolean;
}

export class AqevynError extends Error {
  constructor(message: string, options?: ErrorOptions);
}

export class AqevynApiError extends AqevynError {
  constructor(
    message: string,
    options?: { status?: number; code?: string; details?: unknown }
  );
  status?: number;
  code?: string;
  details?: unknown;
}

export class Aqevyn {
  constructor(options: AqevynOptions);
  /** Number of write operations waiting in the offline queue. */
  readonly pendingCount: number;
  getGameAchievements(options?: AqevynRequestOptions): Promise<GameAchievementsResponse>;
  getPlayerAchievements(options?: AqevynRequestOptions): Promise<PlayerAchievementsResponse>;
  unlock(
    achievementId: string,
    metadata?: Record<string, unknown>,
    options?: AqevynRequestOptions
  ): Promise<UnlockResponse>;
  setProgress(
    achievementId: string,
    progress: number,
    metadata?: Record<string, unknown>,
    options?: AqevynRequestOptions
  ): Promise<ProgressResponse>;
  /** Resolve the current game token, refreshing the cached JWT when needed. */
  resolveAccessToken(forceRefresh?: boolean): Promise<string>;
  /** Replay queued writes in order. Stops at the first failed operation. */
  flushPending(options?: AqevynRequestOptions): Promise<FlushResult>;
}

/** Create an SDK client from the short-lived environment token injected by AQEVYN Launcher. */
export function createAqevynFromLauncherEnvironment(options?: {
  environment?: Record<string, string | undefined>;
  apiUrl?: string;
  gameSlug?: string;
  getAccessToken?: () => string | Promise<string>;
  fetch?: typeof fetch;
  timeoutMs?: number;
  maxRetries?: number;
  retryDelayMs?: number;
  queueOnNetworkFailure?: boolean;
}): Aqevyn;
