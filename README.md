# LatencyTest

**How do you keep a 2-player action game smooth and fair with a 150 ms round
trip and 5% packet loss?**

This project answers by building the same tiny game (top-down, two circles:
move, shoot, dodge) three times, each with a different way of handling latency,
and measuring them under identical conditions:

1. **Naive**: the server simulates, the client displays what it receives.
2. **Prediction**: the client plays its own inputs at once and corrects itself
   when the server answers.
3. **Rollback**: no server; each player guesses the other's inputs, then rewinds
   and resimulates when the guess was wrong.

## Done when

At 150 ms round trip and 5% loss:

- [ ] my character reacts on the very next frame;
- [ ] the opponent moves without visible teleporting: no displayed move larger
      than twice the maximum speed in one frame;
- [ ] both machines end in exactly the same state, compared at the last
      confirmed tick once every message has arrived;
- [ ] a single command produces the charts comparing the three methods.

## Status

| Step | Content | Proof |
|---|---|---|
| 0 | Skeleton: CMake, raylib, one automated test | done, see the [journal](docs/journal.md) |
| 1 | Deterministic simulation, input recording and replay | 10,000 ticks, same hash with two compilers, Debug and Release |
| 2 | Simulated network, split screen | same seed, same fate for each of 10,000 packets, with two compilers, Debug and Release |
| 3 | Naive version with a server | delay between a key and the screen follows the round trip: 167.9 ms on average at 150 ms and 5% loss |
| 4 | Prediction, reconciliation, interpolation | |
| 5 | Rollback with desync detection | |
| 6 | Real UDP | |
| 7 | Automated measurements | |
| 8 | Showcase | |

## Rules

Two players in a closed arena, 60 ticks per second, 60-second matches. Move in
8 directions, fire in the last direction moved. Bullets are slow enough to be
dodged. A hit scores a point and puts both players back at their start.

| | Move | Fire |
|---|---|---|
| Blue | W A S D (Z Q S D on AZERTY) | Space |
| Red | Arrows | Enter |

## Build

Requires CMake 3.25+ and Visual Studio 2022. raylib and doctest are downloaded
at configure time, pinned by checksum.

```
cmake --preset msvc
cmake --build --preset msvc-release
ctest --preset msvc-release
build/msvc/src/app/Release/latency_app.exe
```

The window shows both players' screens side by side, and for each player the
delay between a key and the screen. Hollow circles mark where the players really
are on the server. Network conditions are options, the defaults
being the target ones:

```
build/msvc/src/app/Release/latency_app.exe --rtt 300 --jitter 20 --loss 10 --seed 7
```

Record a match, play the same keys again, then check the recording tick by tick.
A recording holds the keys pressed and the states of the same game without a
network; replaying sends the same keys at the same times through the network:

```
build/msvc/src/app/Release/latency_app.exe --record match.ltrp
build/msvc/src/app/Release/latency_app.exe --replay match.ltrp
build/msvc/src/tools/Release/latency_replay_tool.exe verify match.ltrp
```

Measure the delay between a key and the screen, for a bot match, at the given
network conditions or (with `--sweep`) at every round trip from 0 to 300 ms:

```
build/msvc/src/tools/Release/latency_delay_tool.exe --sweep
```
