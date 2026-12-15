# Host a Dune 2000 lobby

[Project home](../README.md) · [Server source](../tools/d2k_relay_server.cpp) · [Relay core](../src/platform/relay_core.h)

One person runs `d2k-relay`. Everyone else needs only the game client. The server lists rooms, carries lobby chat and relays game traffic when a direct path is unavailable. It does not run the simulation. It needs neither SDL3 nor game data.

## Pick one server archive

| Host | Archive |
| --- | --- |
| Windows x64 | [d2k-relay-Windows-x64.zip](https://github.com/wutaner/dune2000/releases/latest/download/d2k-relay-Windows-x64.zip) |
| macOS 13+ on Apple Silicon | [d2k-relay-macOS-arm64.zip](https://github.com/wutaner/dune2000/releases/latest/download/d2k-relay-macOS-arm64.zip) |
| Linux x86-64 | [d2k-relay-Linux-x86_64.tar.gz](https://github.com/wutaner/dune2000/releases/latest/download/d2k-relay-Linux-x86_64.tar.gz) |
| Linux ARM64 | [d2k-relay-Linux-aarch64.tar.gz](https://github.com/wutaner/dune2000/releases/latest/download/d2k-relay-Linux-aarch64.tar.gz) |

Extract the [server archive](https://github.com/wutaner/dune2000/releases) and open a terminal in that directory.

```sh
./d2k-relay --port 27901
```

On Windows, run `.\d2k-relay.exe --port 27901` in PowerShell. The default is UDP port 27901. The server runs in the foreground. Stop it with Ctrl+C.

## Connect the players

1. Check that the server reports the selected UDP port. For a local test, run the server on the same machine as the client.
2. In the client, choose **Multiplayer → Internet**, enter a handle and set **Relay Server** to `127.0.0.1:27901` for a local test. For a shared game, all players enter the same reachable server address and port. Leave the lobby password blank for the supplied server.
3. Select **Connect**. Have one player create a room and the others join it. Use matching client versions and game data.
4. If a second machine cannot see the lobby, check the address and UDP reachability. The loopback address always refers to the player's own computer.

The standalone server does not supply user accounts. Use a temporary handle. Players connecting directly can learn each other's network addresses.

## Build the server alone

From the repository root, use a C++20 compiler. Keep the [shared header](../src/platform/relay_core.h) in place.

```sh
c++ -std=c++20 -O2 tools/d2k_relay_server.cpp -o d2k-relay
./d2k-relay --help
```

For a Windows build using MinGW-w64, link Winsock.

```sh
x86_64-w64-mingw32-g++ -std=c++20 -O2 -static tools/d2k_relay_server.cpp -lws2_32 -o d2k-relay.exe
```
