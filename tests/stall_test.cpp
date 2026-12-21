#include <doctest/doctest.h>

#include <algorithm>
#include <string>

#include "bots/random_inputs.hpp"
#include "methods/session.hpp"

using namespace std::chrono_literals;

namespace {

// A whole match of random bots; the longest freeze either screen showed, in
// ticks.
int longest_freeze(const net::Conditions& conditions, const methods::Settings& settings) {
    methods::Session game(conditions, 3, settings);
    bots::RandomInputs bots(3);
    while (!sim::match_over(game.true_state())) {
        game.tick(bots.next());
    }
    return std::max(game.metrics(0).longest_freeze, game.metrics(1).longest_freeze);
}

net::Conditions stalling(net::Conditions conditions) {
    conditions.spike_every = 5000ms;
    conditions.spike_length = 500ms;
    return conditions;
}

}  // namespace

TEST_CASE("on a perfect network, every tick brings the opponent's newest key") {
    for (const methods::Method method :
         {methods::Method::kNaive, methods::Method::kPrediction, methods::Method::kRollback}) {
        CAPTURE(static_cast<int>(method));
        CHECK(longest_freeze({}, {.method = method}) == 0);
    }
}

TEST_CASE("a stall of 500 ms freezes the opponent on screen for most of it") {
    // 500 ms is 30 ticks; jitter can shorten it by one, and prediction's
    // interpolation still has 3 ticks of states to show when it starts.
    for (const methods::Method method :
         {methods::Method::kNaive, methods::Method::kPrediction, methods::Method::kRollback}) {
        CAPTURE(static_cast<int>(method));
        const methods::Settings settings{.method = method};
        const int calm = longest_freeze(net::kTargetConditions, settings);
        const int stalled = longest_freeze(stalling(net::kTargetConditions), settings);
        const std::string report = std::string(methods::name(method)) + ": longest freeze " +
                                   std::to_string(calm) + " ticks, " + std::to_string(stalled) +
                                   " with stalls";
        MESSAGE(report);
        const int hidden = method == methods::Method::kPrediction ? 3 : 0;
        CHECK(stalled >= 29 - hidden);
        CHECK(stalled > calm + 10);
    }
}
