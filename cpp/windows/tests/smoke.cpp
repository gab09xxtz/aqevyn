#include "../include/aqevyn.hpp"

int main() {
    aqevyn::Client client;
    std::string response;
    std::string error;
    (void)client.get_game_achievements(response, &error);
    return 0;
}
