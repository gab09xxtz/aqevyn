#!/usr/bin/env node
// Shared AQEVYN mock API server for local tests and SDK smoke checks.
// It implements docs/REST-API.md in memory. It is not a production backend.

import http from "node:http";
import { fileURLToPath } from "node:url";

const MAX_BODY_BYTES = 1024 * 1024;

function base64url(value) {
  return Buffer.from(JSON.stringify(value)).toString("base64url");
}

/** Create a JWT-shaped game token understood by every AQEVYN SDK. */
export function createMockToken({
  gameSlug = "demo-game",
  subject = "player",
  expiresInSeconds = 900
} = {}) {
  const now = Math.floor(Date.now() / 1000);
  return createMockTokenAt({ gameSlug, subject, expiresAt: now + expiresInSeconds });
}

/** Create a token with an absolute exp claim in Unix seconds. */
export function createMockTokenAt({ gameSlug = "demo-game", subject = "player", expiresAt }) {
  const header = base64url({ alg: "HS256", typ: "JWT" });
  const payload = base64url({ sub: subject, game_slug: gameSlug, exp: expiresAt });
  return `${header}.${payload}.mock-signature`;
}

function decodeTokenPayload(token) {
  const parts = token.split(".");
  if (parts.length < 3) return null;
  try {
    return JSON.parse(Buffer.from(parts[1], "base64url").toString("utf8"));
  } catch {
    return null;
  }
}

function defaultState(gameSlug) {
  return {
    gameSlug,
    definitions: [
      { id: "first_win", name: "First Win", description: "Win your first match.", target: 1, hidden: false },
      { id: "collector", name: "Collector", description: "Collect ten items.", target: 10, hidden: false }
    ],
    progress: new Map()
  };
}

function sendJson(res, status, body) {
  const payload = JSON.stringify(body);
  res.writeHead(status, {
    "content-type": "application/json; charset=utf-8",
    "content-length": Buffer.byteLength(payload),
    "cache-control": "no-store"
  });
  res.end(payload);
}

function readBody(req, res) {
  return new Promise(resolve => {
    const chunks = [];
    let size = 0;
    let done = false;
    req.on("data", chunk => {
      if (done) return;
      size += chunk.length;
      if (size > MAX_BODY_BYTES) {
        done = true;
        sendJson(res, 413, { error: "Request body is too large.", code: "PAYLOAD_TOO_LARGE" });
        req.resume();
        resolve({ ok: false });
        return;
      }
      chunks.push(chunk);
    });
    req.on("end", () => {
      if (done) return;
      const raw = Buffer.concat(chunks).toString("utf8").trim();
      if (!raw) {
        resolve({ ok: true, value: null });
        return;
      }
      try {
        resolve({ ok: true, value: JSON.parse(raw) });
      } catch {
        sendJson(res, 400, { error: "Request body is not valid JSON.", code: "INVALID_JSON" });
        resolve({ ok: false });
      }
    });
    req.on("error", () => {
      if (done) return;
      done = true;
      resolve({ ok: false });
    });
  });
}

function authenticate(req, res) {
  const header = req.headers.authorization || "";
  if (!header.startsWith("Bearer ")) {
    sendJson(res, 401, { error: "Missing bearer token.", code: "UNAUTHORIZED" });
    return null;
  }
  const token = header.slice("Bearer ".length).trim();
  const payload = decodeTokenPayload(token);
  if (!payload || typeof payload.sub !== "string" || typeof payload.exp !== "number") {
    sendJson(res, 401, { error: "Invalid game token.", code: "UNAUTHORIZED" });
    return null;
  }
  if (payload.exp <= Math.floor(Date.now() / 1000)) {
    sendJson(res, 401, { error: "Game token expired.", code: "TOKEN_EXPIRED" });
    return null;
  }
  return payload;
}

function findDefinition(state, id) {
  return state.definitions.find(definition => definition.id === id);
}

function playerAchievements(state) {
  return state.definitions.map(definition => {
    const entry = state.progress.get(definition.id);
    return {
      id: definition.id,
      name: definition.name,
      target: definition.target,
      progress: entry ? entry.progress : 0,
      unlocked: Boolean(entry && entry.unlocked),
      unlocked_at: entry ? entry.unlockedAt : null
    };
  });
}

function validateSlug(value, tokenPayload, res) {
  if (typeof value !== "string" || !value) {
    sendJson(res, 400, { error: "game_slug is required.", code: "INVALID_REQUEST" });
    return false;
  }
  if (value !== tokenPayload.game_slug) {
    sendJson(res, 403, { error: "The game token does not belong to this game.", code: "FORBIDDEN" });
    return false;
  }
  return true;
}

function applyProgress(state, definition, progress) {
  const previous = state.progress.get(definition.id);
  const nextProgress = Math.max(previous ? previous.progress : 0, progress);
  const target = typeof definition.target === "number" ? definition.target : 1;
  const unlockedNow = nextProgress >= target;
  const entry = {
    progress: nextProgress,
    unlocked: Boolean((previous && previous.unlocked) || unlockedNow),
    unlockedAt: previous && previous.unlockedAt
      ? previous.unlockedAt
      : unlockedNow ? new Date().toISOString() : null
  };
  state.progress.set(definition.id, entry);
  return entry;
}

export function createMockServer({ gameSlug = "demo-game", state = defaultState(gameSlug) } = {}) {
  const server = http.createServer(async (req, res) => {
    try {
      const url = new URL(req.url || "/", "http://mock.local");
      const path = url.pathname;
      const method = (req.method || "GET").toUpperCase();

      if (method === "GET" && path === "/health") {
        sendJson(res, 200, { ok: true });
        return;
      }

      const tokenPayload = authenticate(req, res);
      if (!tokenPayload) return;

      const refreshMatch = path.match(/^\/api\/games\/([^/]+)\/achievement-token\/refresh$/);
      if (method === "POST" && refreshMatch) {
        const slug = decodeURIComponent(refreshMatch[1]);
        if (!validateSlug(slug, tokenPayload, res)) return;
        const accessToken = createMockToken({ gameSlug: slug, subject: tokenPayload.sub, expiresInSeconds: 900 });
        sendJson(res, 200, { accessToken, expiresIn: 900 });
        return;
      }

      const definitionsMatch = path.match(/^\/api\/games\/([^/]+)\/achievements$/);
      if (method === "GET" && definitionsMatch) {
        const slug = decodeURIComponent(definitionsMatch[1]);
        if (!validateSlug(slug, tokenPayload, res)) return;
        sendJson(res, 200, { game_slug: slug, achievements: state.definitions });
        return;
      }

      if (method === "GET" && path === "/api/players/me/achievements") {
        const slug = url.searchParams.get("game_slug") || "";
        if (!validateSlug(slug, tokenPayload, res)) return;
        sendJson(res, 200, { game_slug: slug, achievements: playerAchievements(state) });
        return;
      }

      if (method === "POST" && (path === "/api/achievements/unlock" || path === "/api/achievements/progress")) {
        const parsed = await readBody(req, res);
        if (!parsed.ok) return;
        const body = parsed.value;
        if (!body || typeof body !== "object" || Array.isArray(body)) {
          sendJson(res, 400, { error: "A JSON object body is required.", code: "INVALID_REQUEST" });
          return;
        }
        if (!validateSlug(body.game_slug, tokenPayload, res)) return;
        if (typeof body.achievement_id !== "string" || body.achievement_id.trim().length === 0) {
          sendJson(res, 400, { error: "achievement_id must be a non-empty string.", code: "INVALID_REQUEST" });
          return;
        }
        const definition = findDefinition(state, body.achievement_id);
        if (!definition) {
          sendJson(res, 404, { error: "Achievement not found.", code: "NOT_FOUND" });
          return;
        }

        if (path.endsWith("/unlock")) {
          const target = typeof definition.target === "number" ? definition.target : 1;
          const entry = applyProgress(state, definition, target);
          sendJson(res, 200, {
            achievement_id: definition.id,
            unlocked: true,
            progress: entry.progress,
            target
          });
          return;
        }

        const progress = body.progress;
        if (typeof progress !== "number" || !Number.isFinite(progress) || progress < 0) {
          sendJson(res, 400, {
            error: "progress must be a finite number greater than or equal to zero.",
            code: "INVALID_PROGRESS"
          });
          return;
        }
        const entry = applyProgress(state, definition, progress);
        sendJson(res, 200, {
          achievement_id: definition.id,
          progress: entry.progress,
          unlocked: entry.unlocked,
          target: definition.target
        });
        return;
      }

      sendJson(res, 404, { error: "Not found.", code: "NOT_FOUND" });
    } catch {
      sendJson(res, 500, { error: "Mock server error.", code: "INTERNAL_ERROR" });
    }
  });

  return { server, state };
}

/** Start the mock server on an ephemeral port by default. */
export function startMockServer({ port = 0, host = "127.0.0.1", gameSlug = "demo-game" } = {}) {
  const { server, state } = createMockServer({ gameSlug });
  return new Promise((resolve, reject) => {
    server.once("error", reject);
    server.listen(port, host, () => {
      const address = server.address();
      const actualPort = typeof address === "object" && address ? address.port : port;
      resolve({
        url: `http://${host}:${actualPort}`,
        port: actualPort,
        state,
        close: () => new Promise(done => server.close(() => done()))
      });
    });
  });
}

async function runFromCli() {
  const args = process.argv.slice(2);
  const portFlag = args.indexOf("--port");
  const port = Number(portFlag >= 0 ? args[portFlag + 1] : process.env.PORT || 8787);
  const gameSlug = process.env.AQEVYN_GAME_SLUG || "demo-game";
  const mock = await startMockServer({ port, host: "0.0.0.0", gameSlug });
  const token = createMockToken({ gameSlug });
  console.log(`AQEVYN mock server listening on ${mock.url}`);
  console.log(`AQEVYN_API_URL=${mock.url}`);
  console.log(`AQEVYN_GAME_SLUG=${gameSlug}`);
  console.log(`AQEVYN_ACHIEVEMENT_TOKEN=${token}`);
  console.log("Press Ctrl+C to stop.");
  const shutdown = () => {
    mock.close().then(() => process.exit(0));
  };
  process.on("SIGINT", shutdown);
  process.on("SIGTERM", shutdown);
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  runFromCli().catch(error => {
    console.error(error);
    process.exit(1);
  });
}
