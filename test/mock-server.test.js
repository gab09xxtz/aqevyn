import test from "node:test";
import assert from "node:assert/strict";
import { Aqevyn, AqevynApiError } from "../src/index.js";
import { createMockToken, createMockTokenAt, startMockServer } from "../tools/mock-server.mjs";

test("mock server: full achievement flow with the shared contract", async t => {
  const mock = await startMockServer();
  t.after(() => mock.close());

  const client = new Aqevyn({
    apiUrl: mock.url,
    gameSlug: "demo-game",
    getAccessToken: () => createMockToken({ gameSlug: "demo-game" })
  });

  const definitions = await client.getGameAchievements();
  assert.ok(definitions.achievements.some(definition => definition.id === "first_win"));
  assert.ok(definitions.achievements.some(definition => definition.id === "collector"));

  const unlocked = await client.unlock("first_win", { source: "test" });
  assert.equal(unlocked.unlocked, true);
  assert.equal(unlocked.progress, 1);

  const progressed = await client.setProgress("collector", 3);
  assert.equal(progressed.progress, 3);
  assert.equal(progressed.unlocked, false);

  // Progress is monotonic: a lower value does not reduce the stored progress.
  const lower = await client.setProgress("collector", 1);
  assert.equal(lower.progress, 3);

  const state = await client.getPlayerAchievements();
  const firstWin = state.achievements.find(entry => entry.id === "first_win");
  const collector = state.achievements.find(entry => entry.id === "collector");
  assert.equal(firstWin.unlocked, true);
  assert.equal(collector.progress, 3);
});

test("mock server: refreshes a near-expiry token and continues the request", async t => {
  const mock = await startMockServer();
  t.after(() => mock.close());

  const now = Math.floor(Date.now() / 1000);
  const client = new Aqevyn({
    apiUrl: mock.url,
    gameSlug: "demo-game",
    getAccessToken: () => createMockTokenAt({ gameSlug: "demo-game", expiresAt: now + 30 })
  });

  const definitions = await client.getGameAchievements();
  assert.ok(Array.isArray(definitions.achievements));
});

test("mock server: rejects an invalid token and an achievement not found", async t => {
  const mock = await startMockServer();
  t.after(() => mock.close());

  const badClient = new Aqevyn({
    apiUrl: mock.url,
    gameSlug: "demo-game",
    getAccessToken: () => "not-a-token"
  });
  await assert.rejects(
    () => badClient.getGameAchievements(),
    error => error instanceof AqevynApiError && error.status === 401
  );

  const client = new Aqevyn({
    apiUrl: mock.url,
    gameSlug: "demo-game",
    getAccessToken: () => createMockToken({ gameSlug: "demo-game" })
  });
  await assert.rejects(
    () => client.unlock("missing_achievement"),
    error => error instanceof AqevynApiError && error.status === 404 && error.code === "NOT_FOUND"
  );
});
