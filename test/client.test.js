import test from "node:test";
import assert from "node:assert/strict";
import { Aqevyn, AqevynApiError, AqevynError } from "../src/index.js";

function makeClient(fetchMock, options = {}) {
  return new Aqevyn({
    apiUrl: "https://api.example.test/",
    gameSlug: "my-game",
    getAccessToken: async () => "temporary-token",
    fetch: fetchMock,
    ...options
  });
}

test("requests game achievements with bearer authentication", async () => {
  let captured;
  const client = makeClient(async (url, init) => {
    captured = { url, init };
    return new Response(JSON.stringify({ achievements: [] }), { status: 200 });
  });

  const result = await client.getGameAchievements();
  assert.deepEqual(result, { achievements: [] });
  assert.equal(captured.url, "https://api.example.test/api/games/my-game/achievements");
  assert.equal(captured.init.headers.authorization, "Bearer temporary-token");
});

test("sends unlock requests with the configured game slug", async () => {
  let payload;
  const client = makeClient(async (_url, init) => {
    payload = JSON.parse(init.body);
    return new Response(JSON.stringify({ unlocked: true }), { status: 200 });
  });

  await client.unlock("first_win");
  assert.deepEqual(payload, { game_slug: "my-game", achievement_id: "first_win" });
});

test("rejects negative progress before making a request", async () => {
  let called = false;
  const client = makeClient(async () => {
    called = true;
    return new Response("{}", { status: 200 });
  });

  await assert.rejects(() => client.setProgress("level_10", -1), AqevynError);
  assert.equal(called, false);
});

test("converts API errors into AqevynApiError", async () => {
  const client = makeClient(async () =>
    new Response(JSON.stringify({ error: "Unauthorized", code: "UNAUTHORIZED" }), { status: 401 })
  );

  await assert.rejects(
    () => client.getPlayerAchievements(),
    error => error instanceof AqevynApiError && error.status === 401 && error.code === "UNAUTHORIZED"
  );
});


test("creates a client from AQEVYN Launcher environment variables", async () => {
  const { createAqevynFromLauncherEnvironment } = await import("../src/index.js");
  let captured;
  const client = createAqevynFromLauncherEnvironment({
    environment: {
      AQEVYN_API_URL: "https://launcher-api.example.test",
      AQEVYN_GAME_SLUG: "my-game",
      AQEVYN_ACHIEVEMENT_TOKEN: "scoped-token"
    },
    fetch: async (url, init) => {
      captured = { url, init };
      return new Response(JSON.stringify({ achievements: [] }), { status: 200 });
    }
  });
  await client.getGameAchievements();
  assert.equal(captured.url, "https://launcher-api.example.test/api/games/my-game/achievements");
  assert.equal(captured.init.headers.authorization, "Bearer scoped-token");
});

test("rejects launcher environment without a scoped token", async () => {
  const { createAqevynFromLauncherEnvironment } = await import("../src/index.js");
  const client = createAqevynFromLauncherEnvironment({
    environment: {
      AQEVYN_API_URL: "https://launcher-api.example.test",
      AQEVYN_GAME_SLUG: "my-game"
    }
  });
  await assert.rejects(() => client.getGameAchievements(), AqevynError);
});


test("refreshes a launcher-scoped JWT before it expires", async () => {
  const encode = value => Buffer.from(JSON.stringify(value)).toString("base64url");
  const makeToken = exp => encode({alg:"HS256",typ:"JWT"}) + "." + encode({sub:"player",exp}) + ".signature";
  const initialToken = makeToken(Math.floor(Date.now()/1000) + 30);
  const renewedToken = makeToken(Math.floor(Date.now()/1000) + 900);
  const calls = [];
  const client = makeClient(async (url, init) => {
    calls.push({url,init});
    if (url.endsWith("/achievement-token/refresh")) {
      return new Response(JSON.stringify({accessToken:renewedToken,expiresIn:900}),{status:200});
    }
    return new Response(JSON.stringify({achievements:[]}),{status:200});
  }, { getAccessToken: async () => initialToken });
  await client.getGameAchievements();
  assert.equal(calls.length,2);
  assert.match(calls[0].url,/achievement-token\/refresh$/);
  assert.equal(calls[0].init.headers.authorization,"Bearer "+initialToken);
  assert.equal(calls[1].init.headers.authorization,"Bearer "+renewedToken);
});


test("shares one token refresh between concurrent API requests", async () => {
  const encode = value => Buffer.from(JSON.stringify(value)).toString("base64url");
  const makeToken = exp => encode({alg:"HS256",typ:"JWT"}) + "." + encode({sub:"player",exp}) + ".signature";
  const initialToken = makeToken(Math.floor(Date.now()/1000) + 30);
  const renewedToken = makeToken(Math.floor(Date.now()/1000) + 900);
  let refreshCalls = 0;
  const client = makeClient(async (url) => {
    if (url.endsWith("/achievement-token/refresh")) {
      refreshCalls++;
      await new Promise(resolve => setTimeout(resolve, 10));
      return new Response(JSON.stringify({accessToken:renewedToken,expiresIn:900}),{status:200});
    }
    return new Response(JSON.stringify({achievements:[]}),{status:200});
  }, { getAccessToken: async () => initialToken });
  await Promise.all([client.getGameAchievements(), client.getPlayerAchievements()]);
  assert.equal(refreshCalls, 1);
});
