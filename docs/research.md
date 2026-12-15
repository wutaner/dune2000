# How to follow a piece of game logic

[Original addresses → C++](original-to-engine.md) · [C++ → original addresses](engine-to-original.md) · [Project home](../README.md)

## Follow a harvester

A harvester has spice to deliver. A building sits between it and the refinery. Where would you put a breakpoint?

| Question | Original entry | Where to start |
| --- | --- | --- |
| Can it enter the next tile? | `0x8d9e20` | [Tile eligibility and occupancy](../src/game/orig_path.cpp#L65) |
| What happens when the route hits a wall? | `0x45eaf0` | [Route search](../src/game/orig_path.cpp#L550) and [following both sides of the wall](../src/game/orig_path.cpp#L454) (`0x45e3b0`) |
| Which corners can it skip? | `0x45fa10` | [Corner removal](../src/game/orig_path.cpp#L856) |
| When does unloading begin? | `0x497b90` | [Approach the dock](../src/game/orig_states.cpp#L570) and [unload on a timer](../src/game/orig_states.cpp#L606) |

For a small experiment, open the [wall test](../src/selftest/test_orig_path.cpp#L148). It puts three blocked cells in an 8 × 4 grid. Read the expected steps, then compare them with the [dead end](../src/selftest/test_orig_path.cpp#L177) and the [boxed-in start](../src/selftest/test_orig_path.cpp#L216). On macOS or Linux, run the path tests with the executable and data paths from the [build guide](../README.md#build-from-source).

```sh
D2K_ONLY_ORIG_PATH=1 "$ENGINE" --data "$DATA" --self-test
```

A second example is the [construction yard deployment check](../src/game/world.cpp#L2249). The vehicle can occupy the center of its own footprint. Another unit on one of the surrounding tiles can still prevent deployment. Search for `0x8fcb60` in the forward index or `GameWorld::can_deploy_mcv` in the reverse index.

## What the links mean

The reference executable is `DUNE2000.DAT` from Gruntmods Edition 1.6.7. Addresses are virtual addresses for this build. A different build may use different addresses.

**SHA-256** `d77acca449d0cd84e03ee11a12798e3c3a9a9b8f00684e8ab0928fd49f12e371`

The original inventory identified 2,385 function entries, including platform and runtime code. This snapshot links **392 entries** to **448 C++ functions**. The reverse index covers 523 C++ functions in total, including 75 with audit records but no address link. The 649 links run in both directions. A single original routine can be split into several helpers. One C++ function can also touch several original routines.

| Evidence | How we assigned the link |
| --- | --- |
| Name | The C++ definition contains an original entry address in its name. The entry exists in the reference inventory. |
| Port log | The porting notes explicitly assign a named helper to this entry. The name resolves to one current definition in that file. |
| Source note | A manually selected point in the simulation tick or deployment check identifies the entry and the corresponding C++ block. |
| Site | A retained C++ operation has a recorded original instruction address. We looked up the containing entry in the original audit. This is a narrower link than a function-level assignment. |

## Why check both directions?

Working forward finds behavior that might have been left out. Working backward asks where each change to game state came from. For example, code that mirrors a refinery identifier for the new engine has a different role from code that changes the amount of spice.

For the reverse table we checked 3,142 historical records of writes, container changes and random draws. We retained 3,031 whose source text matched in the same named function, either on the recorded line or at a unique new location. The comparison ignores spacing and trailing line comments. We left 111 ambiguous or outdated records out. An address appears in the Site column only when the recorded instruction also resolves in the original audit.

| Role | Meaning in the historical audit |
| --- | --- |
| `orig` | An operation attributed to original behavior |
| `mirror` | Another representation of game state |
| `bridge` | Translation between engine data and the simulation |
| `present` | Presentation or UI |
| `modern` | An intentional extension |
| `local` | Local bookkeeping |
| `test` | Test support |

These tables help locate code. A matching address or write cannot establish identical timing, branching or behavior. For example, the new pathfinder has an explicit [iteration guard](../src/game/orig_path.cpp#L33). If you find a difference, include the data version, map, starting conditions, commands, expected result and actual result in a report.

The public tables contain addresses, links and classifications. The original executable, disassembly listings, decompiler output and working notes are excluded. References to `.c` files in comments refer to local research material. They are unnecessary for building or running the engine.
