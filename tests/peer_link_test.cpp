#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>

#include "bots/random_inputs.hpp"
#include "online/peer_link.hpp"

namespace {

// Ports apart from udp_test.cpp's and from the tool's defaults.
online::Config config(int player, int input_delay_ticks = 2) {
    online::Config result = online::local_config(player);
    result.local.port = static_cast<std::uint16_t>(47'311 + player);
    result.remote.port = static_cast<std::uint16_t>(47'311 + (1 - player));
    result.settings.input_delay_ticks = input_delay_ticks;
    return result;
}

std::unique_ptr<online::PeerLink> open(const online::Config& config) {
    std::string error;
    auto link = online::PeerLink::open(config, error);
    REQUIRE_MESSAGE(link != nullptr, error);
    return link;
}

net::Time at_tick(int tick) {
    return net::Time{std::int64_t{tick} * 1'000'000 / sim::kTicksPerSecond};
}

}  // namespace

TEST_CASE("two peer links over real UDP find each other and agree") {
    // Real sockets, but time is given: the test does not wait 10 seconds.
    const auto a = open(config(0));
    const auto b = open(config(1));
    int tick = 0;
    while (!(a->connected() && b->connected()) && tick < 60) {
        ++tick;
        a->poll(at_tick(tick));
        b->poll(at_tick(tick));
    }
    REQUIRE(a->connected());
    REQUIRE(b->connected());

    bots::RandomInputs bots(7);
    for (int i = 0; i < 600; ++i) {
        ++tick;
        a->poll(at_tick(tick));
        b->poll(at_tick(tick));
        const sim::Inputs pressed = bots.next();
        a->tick(pressed[0]);
        b->tick(pressed[1]);
    }
    // Let the last packets arrive.
    for (int i = 0; i < 60; ++i) {
        ++tick;
        a->poll(at_tick(tick));
        b->poll(at_tick(tick));
        a->tick({});
        b->tick({});
    }
    const methods::RollbackPeer& pa = a->peer();
    const methods::RollbackPeer& pb = b->peer();
    CHECK(pa.confirmed_tick() >= 600);
    const std::size_t common = std::min(pa.confirmed_hashes().size(), pb.confirmed_hashes().size());
    REQUIRE(common >= 600);
    CHECK(std::equal(pa.confirmed_hashes().begin(), pa.confirmed_hashes().begin() + common,
                     pb.confirmed_hashes().begin()));
    CHECK_FALSE(pa.desync_tick().has_value());
    CHECK_FALSE(pb.desync_tick().has_value());
    CHECK(a->impairment_stats().lost > 0);  // The added conditions are there.
}

TEST_CASE("a peer with another input delay is refused") {
    const auto a = open(config(0, 2));
    const auto b = open(config(1, 3));
    for (int tick = 1; tick <= 60; ++tick) {
        a->poll(at_tick(tick));
        b->poll(at_tick(tick));
    }
    CHECK_FALSE(a->connected());
    CHECK_FALSE(b->connected());
    REQUIRE(a->refused().has_value());
    CHECK(*a->refused() == "the other player plays with an input delay of 3 ticks");
}

TEST_CASE("a peer playing other rules is refused") {
    online::Config other = config(1);
    other.settings.rules.weapon = sim::Weapon::kHitscan;
    const auto a = open(config(0));
    const auto b = open(other);
    for (int tick = 1; tick <= 60; ++tick) {
        a->poll(at_tick(tick));
        b->poll(at_tick(tick));
    }
    CHECK_FALSE(a->connected());
    CHECK_FALSE(b->connected());
    REQUIRE(a->refused().has_value());
    CHECK(*a->refused() == "the other player plays another weapon or arena");
}
