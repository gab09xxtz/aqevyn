#include "../include/aqevyn.hpp"

int main() {
    aqevyn::Client client;
    std::string response;
    std::string error;

    client.set_retry_policy(3, 250);
    client.set_request_timeouts(5000, 5000, 10000, 10000);
    client.set_max_pending_writes(32);
    client.set_queue_on_network_failure(true);

    if (client.pending_count() != 0) return 1;
    if (client.get_game_achievements(response, &error)) return 2;
    if (error != "AQEVYN client is not initialized.") return 3;

    error.clear();
    if (client.unlock("first_win", "{not-json}", response, &error)) return 4;
    if (error != "metadata_json must be a valid JSON object string.") return 5;

    error.clear();
    if (client.unlock("   ", response, &error)) return 6;
    if (error != "achievement_id must be a non-empty string.") return 7;

    error.clear();
    if (client.set_progress("collector", std::numeric_limits<double>::quiet_NaN(), response, &error)) return 8;
    if (error != "achievement_id and a finite non-negative progress value are required.") return 9;

    return 0;
}
