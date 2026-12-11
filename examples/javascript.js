import { Aqevyn } from "aqevyn";

// The launcher/game integration must provide a short-lived token for this game.
const aqevyn = new Aqevyn({
  apiUrl: "https://YOUR-AQEVYN-WORKER.example.workers.dev",
  gameSlug: "my-game",
  getAccessToken: async () => getTemporaryPlayerToken()
});

await aqevyn.unlock("first_win");
await aqevyn.setProgress("collector", 3);

const achievements = await aqevyn.getGameAchievements();
console.log(achievements);
