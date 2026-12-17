#include <doctest/doctest.h>

#include "app/tick_clock.hpp"

TEST_CASE("10 seconds are 600 ticks, whatever the display rate") {
    for (const int frames_per_second : {30, 50, 60, 144, 165, 239, 1000}) {
        CAPTURE(frames_per_second);
        app::TickClock clock;
        std::int64_t now = 0;
        int ticks = 0;
        for (std::int64_t frame = 1; frame <= 10 * frames_per_second; ++frame) {
            const std::int64_t next = frame * 1'000'000'000 / frames_per_second;
            ticks += clock.advance(next - now);
            now = next;
        }
        CHECK(ticks == 600);
    }
}

TEST_CASE("a long freeze is not caught up in one go") {
    app::TickClock clock;
    CHECK(clock.advance(5'000'000'000) == 15);
    CHECK(clock.advance(0) == 0);
}
