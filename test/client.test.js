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
