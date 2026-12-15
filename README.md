<img src="src/platform/dune2000.png" align="right" width="80" height="80" alt="Dune 2000 Engine red eye icon">

# Dune 2000 Engine

**Play Dune 2000 on Windows, macOS and Linux with your own game files.** Play across platforms, host a lobby, or take on five new computer opponents.

[Download](#play) · [Controls and hotkeys](#controls-and-hotkeys) · [Multiplayer](#multiplayer) · [AI league](#ai-league) · [Build](#build-from-source) · [Watch the story on YouTube](https://www.youtube.com/watch?v=25d52MM0tao)

![An Atreides base under attack, captured during the first episode](docs/screenshots/base-defense.png)

In 1998, my college roommate and I linked our PCs with coaxial cable to play Dune 2000. Years later, I wanted to play it on my Mac with my son on Windows.

This unofficial C++20 and SDL3 engine grew out of that wish. I wanted the old game to feel familiar, right down to the way a harvester tries to get around a wall. You can [trace that route from the original executable to the new code](docs/research.md), or just start a game.

## Play

Bring your own Dune 2000 installation. **Gruntmods Edition 1.6.7** is the reference version. Choose one of the three client downloads below. The original game files are required separately.

| Platform | Download | First launch |
| --- | --- | --- |
| Windows x64 | [Dune2000-Windows-x64.zip](https://github.com/wutaner/dune2000/releases/latest/download/Dune2000-Windows-x64.zip) | Back up your original executable and follow the replacement steps below. |
| macOS 13+ on Apple Silicon | [Dune2000-macOS-arm64.zip](https://github.com/wutaner/dune2000/releases/latest/download/Dune2000-macOS-arm64.zip) | Extract **Dune 2000 Engine.app** and open it. Choose your game folder if prompted. |
| Linux x86-64 | [Dune2000-Linux-x86_64.tar.gz](https://github.com/wutaner/dune2000/releases/latest/download/Dune2000-Linux-x86_64.tar.gz) | Install the SDL3 runtime, extract the archive and run `./dune2000`. On Debian 13, install `libsdl3-0`. |

[All releases](https://github.com/wutaner/dune2000/releases) · [SHA-256 checksums](https://github.com/wutaner/dune2000/releases/latest/download/SHA256SUMS) · [Room server downloads](docs/rooms.md)

The Windows binaries are unsigned. The macOS builds use ad hoc signatures and have not been notarized. Your system may display a warning or block launch.

### Windows installation

1. Close the game. Back up `DUNE2000.EXE` and any existing `SDL3.dll` **outside** the game directory.
2. Extract `Dune2000.exe` and `SDL3.dll` beside the `data` folder. Accept the executable replacement. Leave `DUNE2000.DAT` and `data` untouched.
3. Launch `Dune2000.exe` directly. To revert, remove the two new files and put your backups back.

### Finding your data

Place the executable or app beside `data`, or select the installation folder or its `data` subfolder on first launch. The engine remembers the location after a successful load. Look for `DATA.R16`, `UI_ENG.R16`, `bin/Templates.bin`, `maps` and `Missions` inside `data`. Preserve filename capitalization on Linux.

When launching with arguments, pass `--data "/path/to/Dune 2000/data"`. Command-line runs skip the folder picker. This also works on a Linux desktop without a folder selection service.

<details>
<summary><strong>Save files and custom maps</strong></summary>

Engine saves use `.d2ks` files. Keep a backup before replacing a save. Place custom multiplayer maps in the `maps` subfolder of the save directory, including the corresponding `.ini` if present.

| Platform | Save directory |
| --- | --- |
| Windows | `saves` beside the executable when writable, otherwise normally `%APPDATA%\Dune2000` |
| macOS | `~/Library/Application Support/Dune2000` |
| Linux | `$XDG_DATA_HOME/dune2000` or `~/.local/share/dune2000` |

</details>

## Campaigns and skirmishes

| Choose your next territory | Choose your opponents |
| --- | --- |
| ![Atreides campaign map and available territories](docs/screenshots/campaign.png) | ![Skirmish setup with the red Modern AI eye and two LLM Bridge slots](docs/screenshots/modern-ai.png) |

- **Campaigns.** Play as Atreides, Harkonnen or Ordos. Follow the campaign map, read Mentat briefings, choose missions, save and load, and review the score after each battle. The mission selector also supports Rise of the Mercenaries and Survival when their data is installed.
- **Skirmishes.** Preview a map and choose your House, color, opponents, starting credits, units, tech level, difficulty, crates and sandworms. Click the eye to switch between **Classic AI** and **Modern AI**. The five modern opponents run locally without an API key.
- **Original media.** The engine reads the game's sprites, fonts, voice lines, sound effects, AUD music and VQA movies from your installation. Use the jukebox to choose or repeat a track. Movies require the corresponding video files.
- **Display and sound.** Switch between windowed and fullscreen play, use a widescreen battlefield with an adaptive sidebar, and adjust game speed, scroll rate, music and effects. Use `--res 1920x1080` to request a custom resolution. The client accepts sizes from 640 × 400 through 7680 × 4320.

## Controls and hotkeys

### Build from the keyboard

Press <kbd>B</kbd> once. **Small letters appear in the top-right corner of the building icons in the right sidebar.** Press the letter on the building you want. For a Wind Trap, tap <kbd>B</kbd> then <kbd>W</kbd>. When construction finishes, press <kbd>Q</kbd> and click a valid site.

[![Full Atreides mission screen after pressing B. The right sidebar shows C, W, A, Z, R, G, O, H, L, S and F on the building icons.](docs/screenshots/build-hotkeys.png)](docs/screenshots/build-hotkeys.png)

[Open the full-size screenshot](docs/screenshots/build-hotkeys.png) · Atreides mission 9, second map, with the normal shroud.

| Key | Action |
| --- | --- |
| `B` then a letter | Choose a building from the main sidebar. |
| `U` then a letter | Open upgrades and choose an available building upgrade. |
| `Q` | Enter placement mode for the completed building. |
| `O` | Toggle the Starport panel when available. |
| Right-click while the letters are visible | Dismiss the letter prompts. Pressing the same menu key again also closes them. |

<details>
<summary><strong>All building letters</strong> · use after B or U</summary>

Available icons depend on your House, technology and buildings. The same letters apply across Houses.

| Key | Building | Key | Building | Key | Building |
| --- | --- | --- | --- | --- | --- |
| `C` | Concrete | `V` | Large concrete | `Z` | Wall |
| `W` | Wind Trap | `R` | Refinery | `S` | Silo |
| `A` | Barracks or Sietch | `L` | Light Factory | `F` | Heavy Factory |
| `O` | Outpost | `G` | Gun Turret | `T` | Rocket Turret |
| `H` | High Tech Factory | `M` | Starport | `E` | Repair Pad |
| `I` | IX Research Center | `P` | Palace | `Y` | Construction Yard |

For example, `B` then `O` selects an Outpost, while `O` on its own opens the Starport. [Letter assignments in the source](src/game/modern_input.cpp#L13)

</details>

### Right-click orders

Prefer to select with the left button and issue orders with the right? On the main menu, open **Game Options**, uncheck **Left-Click Orders**, then click **Done**.

| Setting | Left mouse button | Right mouse button |
| --- | --- | --- |
| Checked, the 1998 default | Select and issue orders | Deselect or cancel the current mode |
| Unchecked | Select units or drag a selection box | Issue a contextual order on the battlefield, including move and attack |

Right-click still cancels placement and other active modes. In the sidebar it can cancel production or an upgrade, or remove an item from a pending Starport order.

<details>
<summary>Show the setting in Game Options</summary>

![Game Options with Left-Click Orders checked. Uncheck the last box to enable right-click orders.](docs/screenshots/game-options.png)

</details>

### Selection, groups and camera

**Try this first.** Select a group and press <kbd>Ctrl</kbd> + <kbd>1</kbd>. Move the camera away. Tap <kbd>1</kbd> twice within **400 ms** to select the group and center the camera on it.

| Input | Action |
| --- | --- |
| `Ctrl` + `0–9` | Assign the current selection to a numbered group. |
| `0–9` / `Shift` + digit | Select a group / add it to the current selection. |
| Double-tap a digit / `Alt` + digit | Select and center on that group. |
| Double-click a friendly unit | Select your units of the same type in view. Hold `Shift` to add them. Units with a deploy action keep that action. |
| `E` / `N` | Select units in view / select and center on the next unit. |
| `Home` / `H` | Center on the selection / return to base. |
| `Space` | Jump to the last base alert or reinforcement location. |
| `Ctrl` + `F9–F12` / `F9–F12` | Save / recall one of four camera positions. |
| Middle-button drag / edge scroll / radar drag | Pan the battlefield. The numeric keypad also scrolls with `5` up, `2` down, `1` left and `3` right. |
| Mouse wheel / `↑` / `↓` | Scroll the production sidebar. |

### Orders, saves and display

| Keys | Action |
| --- | --- |
| `S` / `G` / `R` / `X` | Stop / guard / retreat / scatter. |
| `T` / `Y` / `P` | Repair mode / sell mode / set the selected production building as primary. |
| `Ctrl` + `S` / `Ctrl` + `L` | Quick save / quick load in single player. **Quick save writes to slot 1.** |
| `Esc` / `F1` | Open options / show single-player help. Multiplayer help is `Ctrl` + `F1`. |
| `Ctrl` + `F` | Toggle fullscreen during play. On macOS, `Command` + `F` also works. |
| `Ctrl` + `F5` / `F6` / `F7` / `F8` | With `Ctrl` held, switch to 640 × 400, 1024 × 640, 1280 × 720 or 1600 × 900. |
| `M` / `=` | Toggle mute / advance the music. |

## Multiplayer

Use the same engine release and compatible game data on each machine. The client supports **up to eight slots** on maps with enough starting positions. Windows, Mac and Linux clients share the same multiplayer code.

| Mode | How to connect |
| --- | --- |
| LAN | Choose **Multiplayer → LAN** and browse rooms on the local network. |
| Direct IP | Choose **Direct IP** and host or enter a reachable address. The default game port is UDP `27900`. |
| Internet | Run the [standalone room server](docs/rooms.md), then enter its address under **Internet → Relay Server**. The default `127.0.0.1:27901` connects to a server on your own machine. |

![A multiplayer room with two people, a computer player, chat and a map preview](docs/screenshots/multiplayer.png)

- **Room setup.** Preview maps, pick starting positions and teams, add computer players, choose Classic or Modern AI, and set the room options. Password-protected rooms, custom map transfer and lobby chat are supported.
- **During a match.** The clients exchange orders in lockstep and compare simulation checksums. Defeated players can watch the remaining commanders play.
- **Connections.** The networking layer supports IPv4 and IPv6. Internet peers can establish a direct UDP path through NAT hole punching and fall back to relay traffic if the direct path fails. The standalone directory and relay run without SDL3 or game files.
- **Launcher integration.** The client reads `spawn.ini` via `--spawn` and supports CnCNet-style UDP tunnel framing. Use the same engine build for all participants.

| Multiplayer keys | Action |
| --- | --- |
| `Enter`, `F6` or `F8` | Open public chat. Press `Enter` to send and `Esc` to cancel. |
| `F1–F5` | Open private chat with the corresponding player. |
| `A` | Send an alliance order for the owner of a selected unit or building. |
| `Ctrl` + `D` | Propose or accept a tournament draw. |

## AI league

**Classic AI** uses the reconstructed game AI. **Modern AI** picks from five C++ strategies developed over three seasons. A lone opponent has a 35% chance of being Apex. With two or more, the roster includes Apex and draws the other personalities without replacement before repeats.

| Play style | Bot source |
| --- | --- |
| Fast opening and early pressure | [s2_v8_openai_b](src/ai_league/bots/s2_v8_openai_b.cpp) |
| Defense and coordinated pushes | [s3_v3_openai](src/ai_league/bots/s3_v3_openai.cpp) |
| Starport purchases and engineer raids | [s3_v4_gemini](src/ai_league/bots/s3_v4_gemini.cpp) |
| House technology and late-game play | [s3_v5_gemini](src/ai_league/bots/s3_v5_gemini.cpp) |
| Apex, the all-rounder | [s3_v6_apex](src/ai_league/bots/s3_v6_apex.cpp) |

**Run your own league.** All [19 bot versions](src/ai_league/bots/), the [bot API](src/ai_league/bot_api.h), the [headless arena](src/ai_league/arena.cpp) and the [team runner](src/ai_league/team_arena.cpp) are included. Run seeded one-on-ones, uneven teams or free-for-alls across maps and CPU threads. Compare match reports, revise a strategy or tune its parameters with `--evolve`. [Run the examples](docs/ai-league.md).

**Play at a limited pace.** League bots receive observations filtered by fog of war. Season 2 and 3 limit decisions to once every 25 simulation ticks and actions to four per rolling 125 ticks. Modern skirmish opponents have budgets of one, two or four actions per 125 ticks on Easy, Normal and Hard.

**Let an external agent play.** In a skirmish, select the number of **LLM Bridge** slots. In multiplayer you can let an agent control your own side. The [local bridge](src/app/ai_bridge.cpp) accepts newline-delimited JSON over TCP on `127.0.0.1:27910` by default. Use [Python](tools/ai_commander/bridge_client.py), [MCP](tools/ai_commander/mcp_server.py) or the [Gemini, Claude and OpenAI-compatible driver](tools/ai_commander/gemini_commander.py). The driver can send observations to your chosen provider and incur charges. The built-in bots and local arena run offline.

## Explore the code

| Start with a question | Source and experiments |
| --- | --- |
| What happens when a harvester meets a wall? | [Follow the route from the original address to a C++ test](docs/research.md) |
| How does an original routine map to this engine? | [Original → C++](docs/original-to-engine.md) · [C++ → original](docs/engine-to-original.md) |
| Where are the keyboard and mouse shortcuts? | [Input handling](src/main.cpp#L1612) · [Building shortcuts and unit selection](src/game/modern_input.cpp) |
| How does a game get listed in the lobby? | [Server](tools/d2k_relay_server.cpp) · [Relay core](src/platform/relay_core.h) · [Client](src/platform/net_multiplayer.cpp) |

The research index records 649 links between 392 original entry points and 448 C++ functions. Each link identifies its evidence. Use the linked tests to check behavior. An address match alone cannot establish identical timing or results.

## Build from source

Install CMake 3.24 or newer, a C++20 compiler and SDL3 development files with the SDL3 CMake package. For a server-only build, use the [standalone command](docs/rooms.md#build-the-server-alone).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

The client target is `mac-dune2000` on all platforms. The output is `mac-dune2000` on macOS, `dune2000` on Linux and `Dune2000.exe` on Windows. The server target is `d2k-relay`. Multi-configuration generators place these files under `build/Release`. On Windows, place the matching `SDL3.dll` beside the client.

For the [AI league](docs/ai-league.md) and [research](docs/research.md) examples, set the executable and data paths in a POSIX shell.

```sh
ENGINE=./build/mac-dune2000   # Linux builds use ./build/dune2000
DATA="/path/to/Dune 2000/data"
"$ENGINE" --data "$DATA" --list-bots
"$ENGINE" --data "$DATA" --arena --season2 --bot0 s3_v6_apex --bot1 classic --maps 2PLAY1 --games 2 --seed 10001 --threads 2 --verbose
```

On Linux, `cmake --install build --prefix "$HOME/.local"` installs the client, desktop entry and icon. Include `$HOME/.local/bin` in your desktop's PATH.

<details>
<summary><strong>Command-line tools</strong> · missions, screenshots, self-tests and benchmarks</summary>

| Arguments | Purpose |
| --- | --- |
| `--mission A9V2` / `--skirmish 2PLAY1` | Start a mission or a skirmish directly. |
| `--windowed --res 1600x900` | Choose a window and resolution at launch. |
| `--lan` / `--wol` / `--spawn path/to/spawn.ini` | Open a multiplayer screen or start from a launcher configuration. |
| `--dump-screen skirmish_modern --res 1280x800 --dump-ppm setup.ppm` | Save a headless screenshot of the skirmish setup screen. |
| `--self-test` | Run the built-in regression tests with your game data. |
| `--perf-bench 10000` / `--ai-bench 10000` | Run the simulation or AI benchmark. |
| `--ai-listen 27910 --ai-sides 1` / `--ai-headless --ai-sides 1` | Attach a live controller or let a controller step a headless match. |

</details>

## Reporting a difference

Include the engine version, platform, data version, map or mission, and the shortest sequence of actions that shows the difference. For a bot match, include the exact command and seed. Please keep original game files out of reports.

## License and attribution

The engine, room server and league code contributed here are available under the GNU General Public License, version 3 or any later version (`GPL-3.0-or-later`), without warranty. See [LICENSE](LICENSE).

This license covers material the contributors have the right to license. Some compatibility tables and UI elements are derived from the original game. Original game material, artwork shown in screenshots, names and trademarks remain subject to their respective rights. SDL3 is distributed under the zlib license.

This project is not endorsed by or affiliated with EA or its licensors.
