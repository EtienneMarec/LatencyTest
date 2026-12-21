#include "bench/crowd.hpp"

#include <cassert>
#include <utility>

#include "util/random.hpp"

namespace bench {

namespace {

// From the edge of a body to the other side of the arena.
constexpr std::int32_t kLowest = kBodyRadius;
constexpr std::int32_t kHighestX = sim::kArenaWidth - kBodyRadius;
constexpr std::int32_t kHighestY = sim::kArenaHeight - kBodyRadius;

// A speed from 1 to kBodySpeed units, either way.
std::int32_t speed(util::Random& random) {
    const std::int32_t size = 1 + random.below(kBodySpeed);
    return random.below(2) == 0 ? size : -size;
}

// Moves along one axis and bounces off both ends. A body moves at most
// kBodySpeed a tick, far less than the arena, so one bounce is enough.
void move_axis(std::int32_t& position, std::int32_t& velocity, std::int32_t highest) {
    position += velocity;
    if (position < kLowest) {
        position = 2 * kLowest - position;
        velocity = -velocity;
    } else if (position > highest) {
        position = 2 * highest - position;
        velocity = -velocity;
    }
}

// Every pair, in the same order on every machine. The cost grows as the
// square of the crowd, as it does for a game's physics without a grid.
int bounce(std::vector<Body>& crowd) {
    constexpr std::int64_t kTouching = std::int64_t{2} * kBodyRadius * 2 * kBodyRadius;
    int bounces = 0;
    const std::size_t count = crowd.size();
    for (std::size_t i = 0; i < count; ++i) {
        Body& first = crowd[i];
        for (std::size_t j = i + 1; j < count; ++j) {
            Body& second = crowd[j];
            const std::int64_t dx = second.position.x - first.position.x;
            const std::int64_t dy = second.position.y - first.position.y;
            if (dx * dx + dy * dy >= kTouching) {
                continue;
            }
            // Moving towards each other: the gap shrinks along the line
            // between them. Bodies moving apart pass through each other.
            const std::int64_t vx = second.velocity.x - first.velocity.x;
            const std::int64_t vy = second.velocity.y - first.velocity.y;
            if (vx * dx + vy * dy < 0) {
                std::swap(first.velocity, second.velocity);
                ++bounces;
            }
        }
    }
    return bounces;
}

// The same FNV-1a as sim::hash_state, carried on from its value.
class Hash {
public:
    explicit Hash(std::uint64_t start) : value_(start) {}

    void add(std::int32_t signed_value) {
        const auto value = static_cast<std::uint32_t>(signed_value);
        for (int shift = 0; shift < 32; shift += 8) {
            value_ ^= (value >> shift) & 0xFFU;
            value_ *= 0x100000001B3U;
        }
    }

    [[nodiscard]] std::uint64_t value() const { return value_; }

private:
    std::uint64_t value_;
};

}  // namespace

World initial_world(int bodies, std::uint64_t seed, sim::Rules rules) {
    World world{.game = sim::initial_state(rules), .crowd = {}};
    util::Random random(seed);
    world.crowd.reserve(static_cast<std::size_t>(bodies));
    for (int i = 0; i < bodies; ++i) {
        Body body;
        body.position.x = kLowest + random.below(kHighestX - kLowest + 1);
        body.position.y = kLowest + random.below(kHighestY - kLowest + 1);
        body.velocity.x = speed(random);
        body.velocity.y = speed(random);
        world.crowd.push_back(body);
    }
    return world;
}

int step(World& world, const sim::Inputs& inputs) {
    world.game = sim::step(world.game, inputs);
    for (Body& body : world.crowd) {
        move_axis(body.position.x, body.velocity.x, kHighestX);
        move_axis(body.position.y, body.velocity.y, kHighestY);
    }
    return bounce(world.crowd);
}

std::uint64_t hash_world(const World& world) {
    const auto& [game, crowd] = world;
    Hash hash(sim::hash_state(game));
    hash.add(static_cast<std::int32_t>(crowd.size()));
    for (const Body& body : crowd) {
        const auto& [position, velocity] = body;
        hash.add(position.x);
        hash.add(position.y);
        hash.add(velocity.x);
        hash.add(velocity.y);
    }
    return hash.value();
}

Rollback::Rollback(World start) : world_(std::move(start)) {
    // Every slot holds a world of the same size from the start, so that
    // saving never allocates: it copies, as saving a fixed state would.
    saved_.fill(world_);
    inputs_.reserve(sim::kMatchTicks + 1);
}

void Rollback::step_and_save(const sim::Inputs& inputs) {
    step(world_, inputs);
    saved_[world_.game.tick % kKeptWorlds] = world_;
}

void Rollback::play(const sim::Inputs& inputs) {
    inputs_.push_back(inputs);
    step_and_save(inputs);
}

void Rollback::play_again(int ticks) {
    const std::uint32_t present = world_.game.tick;
    const auto back = static_cast<std::uint32_t>(ticks);
    assert(ticks >= 1 && back < kKeptWorlds && back <= present);
    world_ = saved_[(present - back) % kKeptWorlds];
    while (world_.game.tick < present) {
        step_and_save(inputs_[world_.game.tick]);
    }
}

}  // namespace bench
