#include <doctest/doctest.h>

#include <vector>

#include "cli/options.hpp"

using namespace std::chrono_literals;

TEST_CASE("without options, the network has the target conditions") {
    const auto options = cli::parse_options({});
    REQUIRE(options.has_value());
    CHECK(options->conditions[0].latency == 75ms);
    CHECK(options->conditions[0].loss_percent == 5);
    CHECK(options->settings.method == methods::Method::kPrediction);
    CHECK(options->settings.interpolation_ticks == 3);
    CHECK(options->settings.bullets == methods::BulletView::kAllPredicted);
}

TEST_CASE("options are read, and the round trip is split in two") {
    const std::vector<const char*> arguments{"--rtt",       "101", "--jitter",  "3", "--loss", "0",
                                             "--duplicate", "7",   "--reorder", "8", "--seed", "99",
                                             "--buffer",    "3",   "--interp",  "4", "--method", "naive",
                                             "--bullets",   "own"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->conditions[0].latency == 50'500us);
    CHECK(options->conditions[1].latency == 50'500us);
    CHECK(options->conditions[0].jitter == 3ms);
    CHECK(options->conditions[0].loss_percent == 0);
    CHECK(options->conditions[0].duplicate_percent == 7);
    CHECK(options->conditions[0].reorder_percent == 8);
    CHECK(options->seed == 99);
    CHECK(options->settings.buffer_ticks == 3);
    CHECK(options->settings.interpolation_ticks == 4);
    CHECK(options->settings.method == methods::Method::kNaive);
    CHECK(options->settings.bullets == methods::BulletView::kOwnPredicted);
}

TEST_CASE("each player can have its own network") {
    const std::vector<const char*> arguments{"--rtt", "30,200", "--loss", "0,5", "--jitter", "4"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->conditions[0].latency == 15ms);
    CHECK(options->conditions[1].latency == 100ms);
    CHECK(options->conditions[0].loss_percent == 0);
    CHECK(options->conditions[1].loss_percent == 5);
    CHECK(options->conditions[0].jitter == 4ms);  // One value: both players.
    CHECK(options->conditions[1].jitter == 4ms);
    CHECK_FALSE(cli::same_network(*options));
    CHECK(cli::same_network(*cli::parse_options({})));
}

TEST_CASE("the burst length of losses is read, for each player") {
    const auto defaults = cli::parse_options({});
    REQUIRE(defaults.has_value());
    CHECK(defaults->conditions[0].burst_packets == 1);
    const std::vector<const char*> arguments{"--burst", "1,4"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->conditions[0].burst_packets == 1);
    CHECK(options->conditions[1].burst_packets == 4);
    CHECK_FALSE(cli::same_network(*options));
}

TEST_CASE("stalls are read, for each player") {
    const std::vector<const char*> arguments{"--spike-every", "5000", "--spike-length", "0,300"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->conditions[0].spike_every == 5000ms);
    CHECK(options->conditions[1].spike_every == 5000ms);
    CHECK(options->conditions[0].spike_length == 0ms);
    CHECK(options->conditions[1].spike_length == 300ms);
}

TEST_CASE("the weapon and the arena are read") {
    const std::vector<const char*> arguments{"--weapon", "hitscan", "--arena", "crossing"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->settings.rules ==
          sim::Rules{.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kCrossing});
    CHECK(cli::parse_options({})->settings.rules == sim::Rules{});
    const std::vector<const char*> peek{"--arena", "peek"};
    CHECK(cli::parse_options(peek)->settings.rules.arena == sim::Arena::kPeek);
}

TEST_CASE("the hit rule and the rewind limit are read") {
    CHECK(cli::parse_options({})->settings.hit_rule == methods::HitRule::kPresent);
    CHECK(cli::parse_options({})->settings.rewind_limit_ticks == 12);  // 200 ms.
    const std::vector<const char*> arguments{"--hit-rule", "rewind", "--rewind-limit", "1000"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->settings.hit_rule == methods::HitRule::kRewind);
    CHECK(options->settings.rewind_limit_ticks == 60);
    // Whole ticks, rounded down: 50 ms is 3 ticks, 60 ms too.
    const std::vector<const char*> sixty{"--rewind-limit", "60"};
    CHECK(cli::parse_options(sixty)->settings.rewind_limit_ticks == 3);
    // No further back than the server keeps.
    const std::vector<const char*> deep{"--rewind-limit", "1100"};
    CHECK_FALSE(cli::parse_options(deep).has_value());
    const std::vector<const char*> rule{"--hit-rule", "trust"};
    CHECK_FALSE(cli::parse_options(rule).has_value());
}

TEST_CASE("the threshold rule and its threshold are read") {
    CHECK(cli::parse_options({})->settings.rewind_threshold_ticks == 8);  // 140 ms, rounded down.
    const std::vector<const char*> arguments{"--hit-rule", "threshold", "--rewind-threshold", "100"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->settings.hit_rule == methods::HitRule::kThreshold);
    CHECK(options->settings.rewind_threshold_ticks == 6);
    const std::vector<const char*> negative{"--rewind-threshold", "-1"};
    CHECK_FALSE(cli::parse_options(negative).has_value());
}

TEST_CASE("the claim rule, its tolerance and its trade window are read") {
    const auto defaults = cli::parse_options({});
    CHECK(defaults->settings.claim.limit_ticks == 48);  // 800 ms.
    CHECK(defaults->settings.claim.tolerance_px == 8);
    CHECK(defaults->settings.claim.trade_window_ticks == 4);  // 75 ms, rounded down.
    const std::vector<const char*> arguments{"--hit-rule", "claim", "--claim-tolerance", "20",
                                             "--trade-window", "300"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->settings.hit_rule == methods::HitRule::kClaim);
    CHECK(options->settings.claim.tolerance_px == 20);
    CHECK(options->settings.claim.trade_window_ticks == 18);
    const std::vector<const char*> zero{"--trade-window", "0"};
    CHECK(cli::parse_options(zero)->settings.claim.trade_window_ticks == 0);
    const std::vector<const char*> deep{"--trade-window", "1100"};
    CHECK_FALSE(cli::parse_options(deep).has_value());
}

TEST_CASE("rollback options are read") {
    const std::vector<const char*> arguments{"--method", "rollback", "--delay", "2",
                                             "--limit",  "12",       "--late",  "10",
                                             "--sync",   "off"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->settings.method == methods::Method::kRollback);
    CHECK(options->settings.input_delay_ticks == 2);
    CHECK(options->settings.rollback_limit == 12);
    CHECK(options->settings.late_start_ticks == 10);
    CHECK_FALSE(options->settings.time_sync);
    const auto defaults = cli::parse_options({});
    CHECK(defaults->settings.input_delay_ticks == 2);
    CHECK(defaults->settings.rollback_limit == 8);
    CHECK(defaults->settings.late_start_ticks == 0);
    CHECK(defaults->settings.time_sync);
}

TEST_CASE("the server's pace is read") {
    const std::vector<const char*> arguments{"--pace", "follow"};
    const auto options = cli::parse_options(arguments);
    REQUIRE(options.has_value());
    CHECK(options->settings.pace == methods::Pace::kFollow);
    CHECK(cli::parse_options({})->settings.pace == methods::Pace::kOnce);
    const std::vector<const char*> once{"--pace", "once"};
    CHECK(cli::parse_options(once)->settings.pace == methods::Pace::kOnce);
}

TEST_CASE("wrong options are refused") {
    const std::vector<std::vector<const char*>> wrong{
        {"--rtt"},          {"--rtt", "abc"},  {"--rtt", "-1"}, {"--rtt", "10ms"},
        {"--rtt", "10001"}, {"--loss", "101"}, {"--loss", ""},  {"--speed", "3"},
        {"--buffer", "61"}, {"--interp", "61"}, {"--method", "lockstep"}, {"--bullets", "none"},
        {"--delay", "11"},  {"--limit", "0"},  {"--limit", "31"}, {"--late", "601"}, {"--sync", "yes"},
        {"--rtt", "30,"},   {"--rtt", ",30"},  {"--rtt", "30,200,50"}, {"--loss", "5,101"},
        {"--rtt", "30;200"}, {"--burst", "0"}, {"--burst", "101"}, {"--spike-every", "60001"}, {"--spike-length", "10001"}, {"--weapon", "laser"}, {"--arena", "maze"}, {"--arena", ""}, {"--pace", "always"}, {"--pace", ""},
    };
    for (const auto& arguments : wrong) {
        CAPTURE(arguments[0]);
        CHECK_FALSE(cli::parse_options(arguments).has_value());
    }
}

TEST_CASE("a route change is read, for each player") {
    const std::vector<const char*> both{"--rtt-change", "50@20"};
    const auto options = cli::parse_options(both);
    REQUIRE(options.has_value());
    for (const net::Conditions& c : options->conditions) {
        CHECK(c.change_at == 20s);
        CHECK(c.changed_latency == 25ms);
        CHECK(c.latency == 75ms);
    }
    CHECK(cli::same_network(*options));
    const std::vector<const char*> each{"--rtt-change", "30,200@5"};
    const auto per_player = cli::parse_options(each);
    REQUIRE(per_player.has_value());
    CHECK(per_player->conditions[0].changed_latency == 15ms);
    CHECK(per_player->conditions[1].changed_latency == 100ms);
    CHECK(per_player->conditions[1].change_at == 5s);
    const auto defaults = cli::parse_options({});
    REQUIRE(defaults.has_value());
    CHECK(defaults->conditions[0].change_at == 0s);
    for (const char* wrong : {"50", "50@0", "@20", "50@x", "50@", "50,@3"}) {
        CAPTURE(wrong);
        const std::vector<const char*> arguments{"--rtt-change", wrong};
        CHECK_FALSE(cli::parse_options(arguments).has_value());
    }
}
