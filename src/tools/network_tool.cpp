// Sends numbered packets through the simulated network and prints what became
// of each one, as CSV. Two runs can then be compared with any diff tool.

#include <charconv>
#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

#include "cli/options.hpp"
#include "net/simulated_network.hpp"
#include "sim/sim.hpp"
#include "util/bytes.hpp"

int main(int argc, char** argv) {
    const std::span<const char* const> arguments(argv, static_cast<std::size_t>(argc));
    int count = 0;
    bool ok = argc >= 2;
    if (ok) {
        const std::string_view text = arguments[1];
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), count);
        ok = error == std::errc{} && end == text.data() + text.size() && count > 0;
    }
    const auto options =
        ok ? cli::parse_options(arguments.subspan(2)) : std::nullopt;
    if (!options || !cli::same_network(*options)) {
        std::fprintf(stderr, "usage: latency_network_tool <packets> [options, one value each]\n%s",
                     cli::kUsage);
        return 2;
    }

    // One packet per tick. Time moves by 1 ms, the precision of the output.
    struct Fate {
        long long sent_ms = 0;
        std::vector<long long> arrivals_ms;
    };
    std::vector<Fate> fates;
    net::SimulatedNetwork network(options->conditions[0], options->seed);
    const long long last_send_ms = (count - 1) * 1000LL / sim::kTicksPerSecond;
    const long long longest_trip_ms = std::chrono::ceil<std::chrono::milliseconds>(
        options->conditions[0].latency + options->conditions[0].jitter + net::kReorderDelay).count();
    for (long long ms = 0; ms <= last_send_ms + longest_trip_ms; ++ms) {
        network.advance_to(std::chrono::milliseconds(ms));
        while (static_cast<int>(fates.size()) < count &&
               static_cast<long long>(fates.size()) * 1000 / sim::kTicksPerSecond <= ms) {
            util::ByteWriter packet;
            packet.u32(static_cast<std::uint32_t>(fates.size()));
            network.endpoint(0).send(packet.bytes());
            fates.push_back({ms, {}});
        }
        while (const auto packet = network.endpoint(1).receive()) {
            fates[util::ByteReader(*packet).u32()].arrivals_ms.push_back(ms);
        }
    }

    std::printf("packet,sent_ms,received_ms,received_again_ms\n");
    for (std::size_t i = 0; i < fates.size(); ++i) {
        std::printf("%zu,%lld", i, fates[i].sent_ms);
        for (std::size_t copy = 0; copy < 2; ++copy) {
            if (copy < fates[i].arrivals_ms.size()) {
                std::printf(",%lld", fates[i].arrivals_ms[copy]);
            } else {
                std::printf(",");
            }
        }
        std::printf("\n");
    }
    const net::Stats& stats = network.stats(0);
    std::fprintf(stderr, "sent %d, lost %d, duplicated %d, held back %d\n", stats.sent, stats.lost,
                 stats.duplicated, stats.held_back);
    return 0;
}
