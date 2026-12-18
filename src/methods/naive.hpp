#pragma once

#include "methods/client.hpp"

namespace methods {

// The naive method: the screen shows the newest state from the server, as it
// is. Nothing is guessed, so the screen is always one round trip late.
class NaiveClient final : public Client {
public:
    explicit NaiveClient(int player, sim::Rules rules = {}) : player_(player) {
        screen_.state = sim::initial_state(rules);
    }

    void update(std::uint32_t tick, sim::PlayerInput pressed,
                std::span<const protocol::StateMessage> received) override;

    [[nodiscard]] const Screen& screen() const override { return screen_; }
    [[nodiscard]] const ClientMetrics& metrics() const override { return metrics_; }

private:
    int player_;
    Screen screen_;
    ClientMetrics metrics_;  // Stays empty: nothing to correct.
};

}  // namespace methods
