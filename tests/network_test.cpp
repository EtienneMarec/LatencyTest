#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "net/simulated_network.hpp"
#include "util/bytes.hpp"

using namespace net;
using namespace std::chrono_literals;

namespace {

constexpr const Conditions& kTarget = kTargetConditions;

// Arrival time and number of every packet received.
using Trace = std::vector<std::pair<std::int64_t, std::uint32_t>>;

Trace send_numbered(const Conditions& conditions, std::uint64_t seed, std::uint32_t count,
                    int sender = 0, Stats* stats = nullptr) {
    SimulatedNetwork network(conditions, seed);
    Trace trace;
    // One packet every 16 ms, looking for arrivals every millisecond.
    for (std::int64_t ms = 0; ms < 16 * std::int64_t{count} + 1000; ++ms) {
        network.advance_to(std::chrono::milliseconds(ms));
        if (ms % 16 == 0 && ms / 16 < count) {
            util::ByteWriter writer;
            writer.u32(static_cast<std::uint32_t>(ms / 16));
            network.endpoint(sender).send(writer.bytes());
        }
        while (const auto packet = network.endpoint(1 - sender).receive()) {
            util::ByteReader reader(*packet);
            trace.emplace_back(ms, reader.u32());
        }
    }
    if (stats != nullptr) {
        *stats = network.stats(sender);
    }
    return trace;
}

std::set<std::uint32_t> lost(const Trace& trace, std::uint32_t count) {
    std::set<std::uint32_t> missing;
    for (std::uint32_t i = 0; i < count; ++i) {
        missing.insert(i);
    }
    for (const auto& [time, number] : trace) {
        missing.erase(number);
    }
    return missing;
}

bool in_order(const Trace& trace) {
    return std::ranges::is_sorted(trace, {}, [](const auto& entry) { return entry.second; });
}

}  // namespace

TEST_CASE("a perfect network delivers everything at once, in order") {
    const Trace trace = send_numbered({}, 1, 100);

    REQUIRE(trace.size() == 100);
    CHECK(in_order(trace));
    for (const auto& [time, number] : trace) {
        CHECK(time == 16 * number);
    }
}

TEST_CASE("a packet arrives after the latency, not before") {
    SimulatedNetwork network({.latency = 75ms}, 1);
    const std::vector<std::uint8_t> bytes{1, 2, 3};
    network.endpoint(0).send(bytes);

    network.advance_to(75ms - 1us);
    CHECK_FALSE(network.endpoint(1).receive().has_value());

    network.advance_to(75ms);
    CHECK(network.endpoint(0).receive() == std::nullopt);
    CHECK(network.endpoint(1).receive() == bytes);
    CHECK(network.endpoint(1).receive() == std::nullopt);
}

TEST_CASE("the same seed loses the same packets") {
    const Trace first = send_numbered(kTarget, 42, 10'000);
    const Trace second = send_numbered(kTarget, 42, 10'000);

    CHECK_FALSE(lost(first, 10'000).empty());
    CHECK(first == second);
    CHECK(lost(first, 10'000) != lost(send_numbered(kTarget, 43, 10'000), 10'000));
}

TEST_CASE("the lost packets are the same on every machine") {
    // Recorded once. If this changes, older measurements cannot be compared
    // with new ones any more.
    const std::set<std::uint32_t> recorded{12, 17, 19, 35, 68, 80, 187, 197};
    CHECK(lost(send_numbered(kTarget, 42, 200), 200) == recorded);
}

TEST_CASE("the two directions do not lose the same packets") {
    CHECK(lost(send_numbered(kTarget, 42, 1000, 0), 1000) !=
          lost(send_numbered(kTarget, 42, 1000, 1), 1000));
}

TEST_CASE("changing the latency does not change which packets are lost") {
    Conditions slower = kTarget;
    slower.latency = 125ms;
    slower.jitter = 30ms;

    const auto expected = lost(send_numbered(kTarget, 42, 2000), 2000);
    CHECK_FALSE(expected.empty());
    CHECK(expected.size() < 200);
    CHECK(expected == lost(send_numbered(slower, 42, 2000), 2000));
}

TEST_CASE("raising the loss rate keeps the packets already lost") {
    // Two loss rates are then compared on the same bad luck.
    const auto at_5 = lost(send_numbered({.loss_percent = 5}, 42, 2000), 2000);
    const auto at_10 = lost(send_numbered({.loss_percent = 10}, 42, 2000), 2000);

    CHECK(at_10.size() > at_5.size());
    CHECK(std::ranges::includes(at_10, at_5));
}

TEST_CASE("rates match the settings") {
    Stats stats;
    const Trace trace = send_numbered({.loss_percent = 5, .duplicate_percent = 3,
                                       .reorder_percent = 2},
                                      7, 10'000, 0, &stats);

    // Four standard deviations around 500, 285 (3% of the packets not lost) and 190.
    CHECK(stats.sent == 10'000);
    CHECK(std::abs(stats.lost - 500) < 88);
    CHECK(std::abs(stats.duplicated - 285) < 67);
    CHECK(std::abs(stats.held_back - 190) < 55);
    CHECK(lost(trace, 10'000).size() == static_cast<std::size_t>(stats.lost));
    CHECK(trace.size() == static_cast<std::size_t>(stats.sent - stats.lost + stats.duplicated));
    CHECK_FALSE(in_order(trace));
}

TEST_CASE("jitter spreads arrivals around the latency") {
    const Trace trace = send_numbered({.latency = 75ms, .jitter = 10ms}, 7, 5000);

    std::int64_t shortest = 1000;
    std::int64_t longest = 0;
    std::int64_t total = 0;
    for (const auto& [time, number] : trace) {
        const std::int64_t delay = time - 16 * std::int64_t{number};
        shortest = std::min(shortest, delay);
        longest = std::max(longest, delay);
        total += delay;
    }
    CHECK(trace.size() == 5000);
    CHECK(shortest >= 65);
    CHECK(shortest <= 67);
    CHECK(longest >= 84);
    CHECK(longest <= 85);
    // Arrivals are seen at the next whole millisecond: 0.5 ms more on average.
    CHECK(total / 5000 == 75);
}

namespace {

// A perfect wire inside this process: what one end sends, the other gets.
class Loopback final : public Transport {
public:
    void send(std::span<const std::uint8_t> bytes) override {
        queue_.emplace_back(bytes.begin(), bytes.end());
    }
    std::optional<Packet> receive() override {
        if (queue_.empty()) {
            return std::nullopt;
        }
        Packet packet = std::move(queue_.front());
        queue_.erase(queue_.begin());
        return packet;
    }

private:
    std::vector<Packet> queue_;
};

}  // namespace

TEST_CASE("bad luck in front of another transport is the simulated network's") {
    // Direction 0 of a simulated network draws from the first number of its
    // seed's generator.
    constexpr std::uint64_t kSeed = 11;
    constexpr std::uint32_t kCount = 2000;
    Stats simulated_stats;
    const Trace simulated = send_numbered(kTarget, kSeed, kCount, 0, &simulated_stats);

    Loopback wire;
    ImpairedTransport impaired(wire, kTarget, util::Random(kSeed).next());
    Trace trace;
    for (std::int64_t ms = 0; ms < 16 * std::int64_t{kCount} + 1000; ++ms) {
        impaired.advance_to(std::chrono::milliseconds(ms));
        if (ms % 16 == 0 && ms / 16 < kCount) {
            util::ByteWriter writer;
            writer.u32(static_cast<std::uint32_t>(ms / 16));
            impaired.send(writer.bytes());
        }
        while (const auto packet = wire.receive()) {
            util::ByteReader reader(*packet);
            trace.emplace_back(ms, reader.u32());
        }
    }
    CHECK(trace == simulated);
    CHECK(impaired.stats() == simulated_stats);
    CHECK(simulated_stats.lost > 0);
}

TEST_CASE("with no latency, an impaired transport sends at once") {
    Loopback wire;
    ImpairedTransport impaired(wire, {}, 1);
    impaired.send(std::vector<std::uint8_t>{4, 2});
    CHECK(wire.receive() == Packet{4, 2});
    impaired.send(std::vector<std::uint8_t>{5});
    CHECK(impaired.receive() == Packet{5});  // Receiving reads the wire.
}

namespace {

// The fate of `count` packets sent through one direction with no latency or
// jitter: true for each packet lost. Fast enough for a million packets.
std::vector<bool> losses(const Conditions& conditions, std::uint64_t seed, int count) {
    Impairment impairment(conditions, seed);
    std::vector<bool> lost_packets;
    lost_packets.reserve(static_cast<std::size_t>(count));
    const std::vector<std::uint8_t> bytes{1};
    for (int i = 0; i < count; ++i) {
        const Time now{16'000 * std::int64_t{i}};
        impairment.send(now, bytes);
        bool arrived = false;
        while (impairment.take_due(now)) {
            arrived = true;
        }
        lost_packets.push_back(!arrived);
    }
    return lost_packets;
}

}  // namespace

TEST_CASE("losses in bursts keep the share lost, and last as long as asked") {
    for (const int burst : {2, 4, 8}) {
        CAPTURE(burst);
        const std::vector<bool> lost_packets = losses({.loss_percent = 5, .burst_packets = burst}, 7,
                                                      1'000'000);
        int lost_count = 0;
        int runs = 0;
        for (std::size_t i = 0; i < lost_packets.size(); ++i) {
            if (lost_packets[i]) {
                ++lost_count;
                if (i == 0 || !lost_packets[i - 1]) {
                    ++runs;
                }
            }
        }
        const double share = 100.0 * lost_count / 1'000'000.0;
        const double mean_run = static_cast<double>(lost_count) / runs;
        CHECK(std::abs(share - 5.0) < 0.2);
        CHECK(std::abs(mean_run - burst) < 0.2);
    }
}

TEST_CASE("without bursts, losses stay independent") {
    const std::vector<bool> lost_packets = losses({.loss_percent = 5}, 7, 1'000'000);
    int lost_count = 0;
    int runs = 0;
    for (std::size_t i = 0; i < lost_packets.size(); ++i) {
        if (lost_packets[i]) {
            ++lost_count;
            runs += (i == 0 || !lost_packets[i - 1]) ? 1 : 0;
        }
    }
    // A run of independent losses lasts 1 / (1 - 5%) = 1.05 packets on average.
    CHECK(std::abs(static_cast<double>(lost_count) / runs - 1.0 / 0.95) < 0.02);
}

TEST_CASE("bursts change which packets are lost, not when the others arrive") {
    Conditions bursty = kTarget;
    bursty.burst_packets = 4;
    const Trace plain = send_numbered(kTarget, 42, 5000);
    const Trace with_bursts = send_numbered(bursty, 42, 5000);
    const auto lost_plain = lost(plain, 5000);
    const auto lost_bursty = lost(with_bursts, 5000);
    CHECK(lost_plain != lost_bursty);
    // Every packet both let through arrives at the same time, copies included.
    const auto kept = [](const Trace& trace, const std::set<std::uint32_t>& lost_other) {
        Trace result;
        for (const auto& entry : trace) {
            if (!lost_other.contains(entry.second)) {
                result.push_back(entry);
            }
        }
        return result;
    };
    const Trace both_plain = kept(plain, lost_bursty);
    CHECK(both_plain.size() > 4000);
    CHECK(both_plain == kept(with_bursts, lost_plain));
}

TEST_CASE("with bursts, changing the latency does not change which packets are lost") {
    Conditions bursty = kTarget;
    bursty.burst_packets = 4;
    Conditions slower = bursty;
    slower.latency = 125ms;
    slower.jitter = 30ms;

    const auto expected = lost(send_numbered(bursty, 42, 2000), 2000);
    CHECK_FALSE(expected.empty());
    CHECK(expected == lost(send_numbered(slower, 42, 2000), 2000));
}

TEST_CASE("a burst length of 1 is the independent loss") {
    Conditions one = kTarget;
    one.burst_packets = 1;
    CHECK(one == kTarget);
    const std::set<std::uint32_t> recorded{12, 17, 19, 35, 68, 80, 187, 197};
    CHECK(lost(send_numbered(one, 42, 200), 200) == recorded);
}

TEST_CASE("a packet sent during a stall leaves at its end, and order is kept") {
    const Conditions stalling{.latency = 75ms, .spike_every = 1000ms, .spike_length = 300ms};
    Impairment impairment(stalling, 5);
    std::vector<std::int64_t> sent;
    std::vector<std::pair<std::int64_t, std::int64_t>> arrived;  // (time, sent at)
    int delayed = 0;
    std::int64_t longest_wait = 0;  // µs
    for (std::int64_t ms = 0; ms < 20'000; ++ms) {
        const Time now = std::chrono::milliseconds(ms);
        util::ByteWriter writer;
        writer.u32(static_cast<std::uint32_t>(ms));
        impairment.send(now, writer.bytes());
        // In µs: stalls fall at any microsecond.
        const std::int64_t leaves = impairment.stall_end(now).count();
        const std::int64_t wait = leaves - ms * 1000;
        CHECK(wait >= 0);
        CHECK(wait <= 300'000);
        delayed += wait > 0 ? 1 : 0;
        longest_wait = std::max(longest_wait, wait);
        // Received at the first whole ms the packet is due.
        sent.push_back((leaves + 75'000 + 999) / 1000);
        while (const auto packet = impairment.take_due(now)) {
            util::ByteReader reader(*packet);
            arrived.emplace_back(ms, reader.u32());
        }
    }
    // About 20 stalls of 300 ms, so 6,000 ms of packets held.
    CHECK(delayed > 4000);
    CHECK(delayed < 8000);
    CHECK(longest_wait > 299'000);
    REQUIRE(arrived.size() > 19'000);
    for (std::size_t i = 0; i < arrived.size(); ++i) {
        CHECK(arrived[i].second == static_cast<std::int64_t>(i));  // In sending order.
        CHECK(arrived[i].first == sent[i]);
    }
}

TEST_CASE("stalls fall at the same times whatever packets are sent") {
    const Conditions stalling{.latency = 75ms, .loss_percent = 5, .burst_packets = 4,
                              .spike_every = 2000ms, .spike_length = 500ms};
    Impairment busy(stalling, 9);
    Impairment idle(stalling, 9);
    const std::vector<std::uint8_t> bytes{1};
    int stalled = 0;
    for (std::int64_t ms = 0; ms < 60'000; ++ms) {
        const Time now = std::chrono::milliseconds(ms);
        if (ms % 16 == 0) {
            busy.send(now, bytes);
            while (busy.take_due(now)) {
            }
        }
        CHECK(busy.stall_end(now) == idle.stall_end(now));
        stalled += idle.stall_end(now) > now ? 1 : 0;
    }
    CHECK(stalled > 0);
}

TEST_CASE("stalls do not change which packets are lost") {
    Conditions stalling = kTarget;
    stalling.spike_every = 5000ms;
    stalling.spike_length = 300ms;
    CHECK(lost(send_numbered(stalling, 42, 2000), 2000) == lost(send_numbered(kTarget, 42, 2000), 2000));
    CHECK(send_numbered(stalling, 42, 2000) != send_numbered(kTarget, 42, 2000));
}

TEST_CASE("without stalls, nothing waits") {
    Impairment impairment(kTarget, 3);
    for (std::int64_t ms = 0; ms < 10'000; ms += 7) {
        const Time now = std::chrono::milliseconds(ms);
        CHECK(impairment.stall_end(now) == now);
    }
}

// A route change at 1 s, from 150 to 50 ms round trip: every packet is lost,
// copied, held back and jittered as without it, and only the packets leaving
// from 1 s on arrive 50 ms sooner; some of them overtake packets sent before.
TEST_CASE("a route change moves arrivals, not what happens to each packet") {
    Conditions rerouted = kTarget;
    rerouted.change_at = 1s;
    rerouted.changed_latency = 25ms;
    Conditions off = kTarget;
    off.changed_latency = 25ms;  // No time given: no change.
    constexpr std::uint32_t kCount = 200;
    Stats plain_stats;
    Stats rerouted_stats;
    const Trace plain = send_numbered(kTarget, 11, kCount, 0, &plain_stats);
    const Trace changed = send_numbered(rerouted, 11, kCount, 0, &rerouted_stats);
    CHECK(send_numbered(off, 11, kCount) == plain);
    CHECK(plain_stats == rerouted_stats);
    CHECK(plain_stats.lost > 0);
    CHECK(plain_stats.duplicated > 0);
    CHECK(plain_stats.held_back > 0);

    // Arrival times of each packet, copies included.
    const auto by_number = [](const Trace& trace) {
        std::map<std::uint32_t, std::vector<std::int64_t>> arrivals;
        for (const auto& [time, number] : trace) {
            arrivals[number].push_back(time);
        }
        for (auto& [number, times] : arrivals) {
            std::ranges::sort(times);
        }
        return arrivals;
    };
    const auto plain_arrivals = by_number(plain);
    auto changed_arrivals = by_number(changed);
    REQUIRE(plain_arrivals.size() == changed_arrivals.size());
    for (const auto& [number, times] : plain_arrivals) {
        CAPTURE(number);
        std::vector<std::int64_t> expected = times;
        if (16 * std::int64_t{number} >= 1000) {  // Sent at 16 ms each.
            for (std::int64_t& time : expected) {
                time -= 50;
            }
        }
        CHECK(changed_arrivals[number] == expected);
    }
    // A packet sent after the change arrives before one sent before it.
    const auto sent_before = [](std::uint32_t number) { return 16 * std::int64_t{number} < 1000; };
    const bool overtaken = std::ranges::any_of(changed, [&](const auto& early) {
        return !sent_before(early.second) &&
               std::ranges::any_of(changed, [&](const auto& late) {
                   return late.first > early.first && sent_before(late.second);
               });
    });
    CHECK(overtaken);
}
