#include <doctest/doctest.h>

#include <vector>

#include "cli/options.hpp"

using namespace std::chrono_literals;

TEST_CASE("without options, the network has the target conditions") {
    const auto options = cli::parse_options({});
    REQUIRE(options.has_value());
    CHECK(options->conditions.latency == 75ms);
    CHECK(options->conditions.loss_percent == 5);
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
    CHECK(options->conditions.latency == 50'500us);
    CHECK(options->conditions.jitter == 3ms);
    CHECK(options->conditions.loss_percent == 0);
    CHECK(options->conditions.duplicate_percent == 7);
    CHECK(options->conditions.reorder_percent == 8);
    CHECK(options->seed == 99);
    CHECK(options->settings.buffer_ticks == 3);
    CHECK(options->settings.interpolation_ticks == 4);
    CHECK(options->settings.method == methods::Method::kNaive);
    CHECK(options->settings.bullets == methods::BulletView::kOwnPredicted);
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

TEST_CASE("wrong options are refused") {
    const std::vector<std::vector<const char*>> wrong{
        {"--rtt"},          {"--rtt", "abc"},  {"--rtt", "-1"}, {"--rtt", "10ms"},
        {"--rtt", "10001"}, {"--loss", "101"}, {"--loss", ""},  {"--speed", "3"},
        {"--buffer", "61"}, {"--interp", "61"}, {"--method", "lockstep"}, {"--bullets", "none"},
        {"--delay", "11"},  {"--limit", "0"},  {"--limit", "31"}, {"--late", "601"}, {"--sync", "yes"},
    };
    for (const auto& arguments : wrong) {
        CAPTURE(arguments[0]);
        CHECK_FALSE(cli::parse_options(arguments).has_value());
    }
}
