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

    return 0;
}
