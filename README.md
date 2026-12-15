<img src="src/platform/dune2000.png" align="right" width="88" height="88" alt="Modern AI red eye">

# Dune 2000 Engine

**Play Dune 2000 on Windows, macOS and Linux with your own game files.**

[Download the engine or room server](https://github.com/wutaner/dune2000/releases) · [Run a bot tournament](docs/ai-league.md) · [Explore the reverse engineering](docs/research.md)

In 1998, my college roommate and I linked our PCs with coaxial cable to play Dune 2000. Years later, I wanted to play it on my Mac with my son. That became this project.

This is an unofficial C++20 and SDL3 reimplementation. The aim is to preserve the original gameplay, quirks included. You can switch between Classic AI and five modern opponents, play over LAN or Direct IP, or host an Internet lobby. The same engine runs headless for bot development.

## Play

You need an existing installation. **Gruntmods Edition 1.6.7** is the reference version. The downloads omit the original executable and game data files. Choose one client archive from [Releases](https://github.com/wutaner/dune2000/releases). Files starting with `d2k-relay` are for lobby hosts.

| Platform | Client archive | Start here |
| --- | --- | --- |
| Windows x64 | `Dune2000-Windows-x64.zip` | Follow the replacement steps below. |
| macOS 13+ on Apple Silicon | `Dune2000-macOS-arm64.zip` | Extract **Dune 2000 Engine.app** and open it. Select your game folder when prompted. |
| Linux x86-64 | `Dune2000-Linux-x86_64.tar.gz` | Install the SDL3 runtime, extract the archive and run `./dune2000`. On Debian 13 the package is `libsdl3-0`. |

The Windows build is unsigned. The macOS build is ad hoc signed and has not been notarized. Your system may display a warning or block the download at launch. Checksums for the client and room server archives are in `SHA256SUMS`.

### Windows installation

1. Close the game. Back up `DUNE2000.EXE` and any existing `SDL3.dll` **outside** the game directory.
2. Extract `Dune2000.exe` and `SDL3.dll` beside the `data` folder. Accept the executable replacement. Leave `DUNE2000.DAT` and `data` untouched.
3. Launch `Dune2000.exe` directly. To restore the previous version, remove the two new files and put your backups back.

### Finding your data

The engine checks beside the executable or app. If prompted, select the installation folder or its `data` subfolder. The engine remembers the location after a successful load. Look for `DATA.R16`, `UI_ENG.R16`, `bin/Templates.bin`, `maps` and `Missions` inside `data`. Keep the original capitalization on Linux.

For a terminal launch, pass `--data "/path/to/Dune 2000/data"`. Command-line runs skip the folder picker. This also works on desktops without a folder selection service.

## Play together

For a local game, choose **Multiplayer → LAN**. For a known host, choose **Direct IP**. To browse rooms, choose **Internet** and enter the host's address in **Relay Server**. The default `127.0.0.1:27901` points to your own machine.

The [standalone room server](docs/rooms.md) provides room discovery, lobby chat and UDP relay. Peers can switch to a direct connection when available. Only the person operating the lobby needs the server package.

## Explore the code

| Start with a question | Source and experiments |
| --- | --- |
| How does a harvester find its way around a wall? | [Follow one route from the original address to the C++ test](docs/research.md) |
| Which pieces of the original game map to this code? | [Original → engine](docs/original-to-engine.md) · [Engine → original](docs/engine-to-original.md) |
| How do the computer opponents differ? | [Meet the five opponents](docs/ai-league.md) · [All 19 league bots](src/ai_league/bots/) |
| How can I tune a bot or run a five-way match? | [Headless league recipes](docs/ai-league.md) · [Parameter optimizer](src/ai_league/arena.cpp#L746) |
| How does a game get listed in the lobby? | [Server](tools/d2k_relay_server.cpp) · [Shared relay logic](src/platform/relay_core.h) · [Client](src/platform/net_multiplayer.cpp) |

## Build from source

Install CMake 3.24 or newer, a C++20 compiler and SDL3 development files with the SDL3 CMake package. For a server-only build, use the [standalone command](docs/rooms.md#build-the-server-alone).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

The client target is `mac-dune2000` on all platforms. The output is `mac-dune2000` on macOS, `dune2000` on Linux and `Dune2000.exe` on Windows. The server target is `d2k-relay`. Multi-configuration generators place these files under `build/Release`. On Windows, place the matching `SDL3.dll` beside the client.

To use the examples in the [research notes](docs/research.md) and [AI league guide](docs/ai-league.md), set these two paths in your shell.

```sh
ENGINE=./build/mac-dune2000   # Linux builds use ./build/dune2000
DATA="/path/to/Dune 2000/data"
"$ENGINE" --data "$DATA" --list-bots
```

On Linux, `cmake --install build --prefix "$HOME/.local"` installs the client, desktop entry and icon. Make sure `$HOME/.local/bin` is on your desktop's PATH.

## Reporting a difference

Include the engine version, platform, game data version, map or mission, and the shortest sequence of actions that shows the difference. For a bot match, include the exact command and seed. Please keep original game files out of reports.

## License and attribution

The engine, room server and league code contributed here are available under the GNU General Public License, version 3 or any later version (`GPL-3.0-or-later`), without warranty. See [LICENSE](LICENSE).

This license covers material the contributors have the right to license. Some compatibility tables and UI elements are derived from the original game. Original game material, artwork, names and trademarks remain subject to their respective rights. SDL3 is distributed under the zlib license. This independent project has no affiliation with the original developers or publishers.
