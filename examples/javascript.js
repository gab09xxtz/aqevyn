import { Aqevyn } from "aqevyn";

// The launcher/game integration must provide a short-lived token for this game.
const aqevyn = new Aqevyn({
  apiUrl: "https://YOUR-AQEVYN-WORKER.example.workers.dev",
  gameSlug: "my-game",
  getAccessToken: async () => getTemporaryPlayerToken(),
  timeoutMs: 15000,
  maxRetries: 2,
  retryDelayMs: 300,
  queueOnNetworkFailure: true
});

await aqevyn.unlock("first_win", { source: "level_1" });
await aqevyn.setProgress("collector", 3, { zone: "forest" });

const controller = new AbortController();
const achievements = await aqevyn.getGameAchievements({ signal: controller.signal });
console.log(achievements);

// Replay writes that failed while the network was down.
if (aqevyn.pendingCount > 0) {
  const result = await aqevyn.flushPending();
  console.log(result);
}
