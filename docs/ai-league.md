# Run the AI league

[Project home](../README.md) · [Bot sources](../src/ai_league/bots/) · [Observation and action API](../src/ai_league/bot_api.h)

The bots are C++ strategies. You can replay their matchups and search for better parameters on your own machine with the same executable you use to play. The arena runs headless and needs the original game data. No API key, model download or network account is required.

## Meet the five skirmish opponents

The league contains 19 bot versions across three seasons. **Modern AI** draws from these five. You can also play against the classic game AI.

| Bot ID and source | What to watch for |
| --- | --- |
| [`s2_v8_openai_b`](../src/ai_league/bots/s2_v8_openai_b.cpp) | Early pressure and a fast opening |
| [`s3_v3_openai`](../src/ai_league/bots/s3_v3_openai.cpp) | Defense and coordinated pushes |
| [`s3_v4_gemini`](../src/ai_league/bots/s3_v4_gemini.cpp) | Starport purchases and engineer raids |
| [`s3_v5_gemini`](../src/ai_league/bots/s3_v5_gemini.cpp) | House-specific technology and late-game play |
| [`s3_v6_apex`](../src/ai_league/bots/s3_v6_apex.cpp) | A generalist that combines several approaches |

With one computer opponent, Apex has a 35% chance of appearing. With two or more, Apex is guaranteed a slot and the other four personalities are sampled without replacement before repeats. The match seed controls the shuffle. [Roster selection and difficulty](../src/ai_league/builtin_ai.cpp#L234)

## Run a pair of games

Set `ENGINE` and `DATA` as shown in the [build guide](../README.md#build-from-source). These examples use a POSIX shell. Run the same flags with your platform's executable on Windows.

```sh
"$ENGINE" --data "$DATA" --list-bots

"$ENGINE" --data "$DATA" --arena --season2 \
  --bot0 s3_v6_apex --bot1 classic --maps 2PLAY1 \
  --games 2 --seed 10001 --threads 2 --verbose
```

Look for `SWAP` in the second game. The arena alternates seats and reports the map, seed, houses, elapsed ticks and result. Houses can change between games. Two games check the setup. Use more maps, paired runs and fresh seeds when comparing changes.

## Evolve a strategy

There were two ways to improve a bot. An author could read match reports and change its C++ decisions. For bots that expose tunable settings, the built-in optimizer could also try new values without recompiling. The source for both the policies and the experiment runner is here.

```sh
"$ENGINE" --data "$DATA" --evolve --season2 \
  --bot0 s3_v6_apex --bot1 s2_v8_openai_b --maps 2PLAY1 \
  --evolve-gens 1 --evolve-pop 2 --evolve-games 2 \
  --games 2 --max-ticks 12000 --seed 10001 --threads 2
```

This small run scores the starting values and two mutations over two games each. It can run additional confirmation games for a promising candidate. It prints `BEST PARAMS` and runs a final two-game benchmark. The short tick cap can cause timeouts. An unchanged baseline is a valid result.

The [evolution loop](../src/ai_league/arena.cpp#L746) scores wins, losses, draws and the difference in spice harvested. It keeps the selected parameters in memory. To try them again, pass the reported string as `--bot0-params "key=value,..."` to `--arena` and pick a different `--seed`. Keep the baseline and the candidate on the same maps and evaluation seeds. The optimizer does not write changes back into the bot source.

## Try team play and free-for-all

```sh
"$ENGINE" --data "$DATA" --season3 \
  --team0 s3_v6_apex --team1 s3_v3_openai,s3_v4_gemini \
  --maps 4PLAY1 --games 2 --seed 10001 --threads 2 --verbose

"$ENGINE" --data "$DATA" --season3 \
  --ffa s3_v6_apex,s2_v8_openai_b,s3_v3_openai,s3_v5_gemini,s3_v4_gemini \
  --maps 8PLAY1 --games 2 --seed 10001 --threads 2
```

[Season 3 scheduling](../src/ai_league/team_arena.cpp#L147) pairs equal-sized teams across seats. An uneven matchup and a free-for-all have their own schedules. Use `--signals-off` to measure how much team communication helps. Season 3 and `--evolve` are separate modes.

## How the competition works

- **Observation.** The [arena constructs a view for one side](../src/ai_league/arena.cpp#L229). The [bot interface](../src/ai_league/bot_api.h#L317) receives fog-of-war-filtered observations and returns actions.
- **Pace.** Season 1 allowed unlimited actions. The Season 2 preset and Season 3 give league bots a decision every 25 simulation ticks and a rolling budget of four actions per 125 ticks. At 25 ticks per second, that is 48 actions per simulated minute. In skirmishes the modern roster also has lower budgets for Easy and Normal.
- **Comparison.** Keep the engine, opponents and scoring fixed. Use only information supplied by the bot interface. Freeze each candidate before evaluation. To repeat the blind challenge, develop against match results without inspecting the other entrants' source. This is a competition rule. The repository makes the policies available for study.
- **Extending the roster.** A new version implements `LeagueBot`, registers a distinct ID via `D2K_REGISTER_LEAGUE_BOT` and adds its translation unit to [CMake](../CMakeLists.txt). Implement `default_params()` and `set_params()` to support the optimizer. Rebuild and check `--list-bots`.

The separate [AI bridge](../src/app/ai_bridge.cpp) supports external controllers. The [Python client](../tools/ai_commander/bridge_client.py), [MCP server](../tools/ai_commander/mcp_server.py) and [model driver](../tools/ai_commander/gemini_commander.py) are optional. The model driver can send game observations to your selected provider and incur charges. The local league commands above do not use it.
