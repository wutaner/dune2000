#!/usr/bin/env python3
"""Live or headless LLM Commander for Dune 2000 (Gemini, Claude, and OpenAI-compatible APIs).

Examples:
  # 1. Play against Gemini live (you = side 0, Gemini = side 1):
  ./build/mac-dune2000 --skirmish 2PLAY1 --windowed --ai-listen 27910 --ai-sides 1 &
  GEMINI_API_KEY=... uv run python tools/ai_commander/gemini_commander.py --provider gemini --side 1 --chat

  # 2. Play against Claude live:
  ANTHROPIC_API_KEY=... uv run python tools/ai_commander/gemini_commander.py --provider claude --side 1 --chat

  # 3. Play against GPT / DeepSeek / local Ollama (OpenAI-compatible):
  OPENAI_API_KEY=... uv run python tools/ai_commander/gemini_commander.py --provider openai --openai-base https://api.openai.com/v1 --model gpt-4o-mini --side 1 --chat
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import time
import urllib.error
import urllib.request
from typing import Any

from bridge_client import D2kBridgeClient

SYSTEM_PROMPT = """You are a ruthless, high-skill Dune 2000 RTS commander playing to WIN against a human or AI opponent.
A local tactical aide already handles trivial chores (auto-placing finished buildings, deploying MCV, emergency base defense, repairing damaged key buildings). Focus YOUR brain on macro economy, unit production, scouting, and decisive army attacks!

CRITICAL DUNE 2000 RULES:
1. NO ATTACK-MOVE: NEVER use `attack_pos` on empty ground.
   - March / scout: `{"op":"move","unit_ids":[...],"x":X,"y":Y}`
   - Kill visible enemies: ALWAYS `attack_unit` (`target_id`) or `attack_building` (`target_id`).
   - Hold ground & auto-fire: `guard`.
2. USE `tactical_summary` FIRST:
   - `idle_combat_ids` = your ready combat units (excludes Harvesters/MCV/Carryalls). Mass at least 4-6 combat units before launching a main assault, unless you are sniping an undefended enemy Harvester!
   - DO NOT interrupt units already in `state: "moving"` or `"attacking"`, unless redirecting them to kill a high-priority visible enemy or defend your base.
3. WINNING MACRO ORDER:
   - Keep `power_margin >= 50`: if low power or margin < 40, queue a Wind Trap (`behavior=0`, `power_delta<0`).
   - Core build order: Wind Trap -> Refinery (free Harvester!) -> Barracks -> Heavy Factory -> 2nd Refinery -> Outpost -> Gun/Rocket Turrets -> High Tech / Starport / Palace.
   - ALWAYS keep your Heavy Factory & Barracks producing when `total_credits >= 800`! Prefer Combat Tanks, Missile Tanks, Siege Tanks, Quads, and Troopers (not just light infantry).
   - Upgrade Barracks & Heavy Factory when you have >= 1500 cash so you unlock Troopers / Missile Tanks / Siege Tanks.
4. TARGET PRIORITY:
   - Snipe enemy Harvesters (`behavior=1`) and Refineries (`behavior=4`) to starve their economy, then crush their Construction Yard (`behavior=2`) and Factories.
   - If no enemies are visible yet, send 1-2 `idle_scout_ids` to `scout_targets` (or `remembered_enemy_base_coords`).

OUTPUT FORMAT:
Reply ONLY with a single JSON object (no markdown fences):
{
  "thought": "1-sentence strategic plan",
  "chat": "optional short witty taunt/status (<=60 chars, or empty string)",
  "actions": [
    {"op": "start_building", "type": 41},
    {"op": "upgrade_building", "type": 41},
    {"op": "train_unit", "type": 9, "count": 2},
    {"op": "move", "unit_ids": [3, 4], "x": 32, "y": 32},
    {"op": "attack_unit", "unit_ids": [5, 6, 7], "target_id": 21},
    {"op": "attack_building", "unit_ids": [5, 6, 7], "target_id": 9},
    {"op": "guard", "unit_ids": [8]}
  ]
}
Keep `actions` focused (0 to 8 high-impact actions). Always use exact integer `type` and `id` from the observation!"""


def call_gemini(api_key: str, model: str, obs_text: str) -> str:
    url = f"https://generativelanguage.googleapis.com/v1beta/models/{model}:generateContent?key={api_key}"
    body = {
        "system_instruction": {"parts": [{"text": SYSTEM_PROMPT}]},
        "contents": [{"role": "user", "parts": [{"text": obs_text}]}],
        "generationConfig": {
            "temperature": 0.3,
            "responseMimeType": "application/json",
            "maxOutputTokens": 1024,
        },
    }
    req = urllib.request.Request(
        url,
        data=json.dumps(body).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=30) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    candidates = data.get("candidates") or []
    if not candidates:
        return "{}"
    parts = candidates[0].get("content", {}).get("parts", [])
    return "".join(p.get("text", "") for p in parts)


def call_claude(base_url: str, api_key: str, model: str, obs_text: str) -> str:
    url = base_url.rstrip("/") + "/v1/messages"
    body = {
        "model": model,
        "max_tokens": 1024,
        "temperature": 0.3,
        "system": SYSTEM_PROMPT,
        "messages": [{"role": "user", "content": obs_text}],
    }
    headers = {
        "Content-Type": "application/json",
        "x-api-key": api_key,
        "anthropic-version": "2023-06-01",
    }
    req = urllib.request.Request(url, data=json.dumps(body).encode("utf-8"), headers=headers, method="POST")
    with urllib.request.urlopen(req, timeout=30) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    blocks = data.get("content") or []
    return "".join(b.get("text", "") for b in blocks if b.get("type") == "text")


def call_openai_compat(base_url: str, api_key: str, model: str, obs_text: str) -> str:
    url = base_url.rstrip("/") + "/chat/completions"
    body = {
        "model": model,
        "temperature": 0.3,
        "response_format": {"type": "json_object"},
        "messages": [
            {"role": "system", "content": SYSTEM_PROMPT},
            {"role": "user", "content": obs_text},
        ],
    }
    headers = {"Content-Type": "application/json"}
    if api_key:
        headers["Authorization"] = f"Bearer {api_key}"
    req = urllib.request.Request(url, data=json.dumps(body).encode("utf-8"), headers=headers, method="POST")
    with urllib.request.urlopen(req, timeout=30) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    choices = data.get("choices") or []
    if not choices:
        return "{}"
    return choices[0].get("message", {}).get("content", "{}")


def extract_json(raw: str) -> dict[str, Any]:
    raw = raw.strip()
    if raw.startswith("```"):
        raw = re.sub(r"^```(?:json)?\s*", "", raw)
        raw = re.sub(r"\s*```$", "", raw)
    try:
        return json.loads(raw)
    except json.JSONDecodeError:
        m = re.search(r"\{.*\}", raw, re.S)
        if m:
            try:
                return json.loads(m.group(0))
            except json.JSONDecodeError:
                pass
    return {"thought": "parse_error", "actions": []}


def dist_manhattan(ax: int, ay: int, bx: int, by: int) -> int:
    return abs(ax - bx) + abs(ay - by)


def build_tactical_summary(obs: dict[str, Any]) -> dict[str, Any]:
    """Pre-digest raw battlefield state into high-signal tactical facts for the LLM."""
    eco = obs.get("economy", {})
    bx, by = (obs.get("base_center") or [32, 32])[:2]
    own_bldgs = obs.get("own_buildings", [])
    own_units = obs.get("own_units", [])
    enemy_units = obs.get("visible_enemy_units", [])
    enemy_bldgs = obs.get("visible_enemy_buildings", [])

    # Combat units vs support units
    idle_combat: list[int] = []
    idle_scouts: list[int] = []
    total_combat = 0
    harvesters = 0
    for u in own_units:
        beh = int(u.get("behavior", 0))
        if beh == 1:
            harvesters += 1
            continue
        if beh in (2, 6):  # Carryall, MCV
            continue
        total_combat += 1
        if u.get("state") == "idle":
            uid = int(u["id"])
            idle_combat.append(uid)
            uname = str(u.get("name", "")).upper()
            if any(k in uname for k in ("TRIKE", "QUAD", "RAIDER", "INF")):
                idle_scouts.append(uid)

    # Own building counts by name
    bldg_counts: dict[str, int] = {}
    under_attack_bldgs: list[dict[str, Any]] = []
    for b in own_bldgs:
        bn = str(b.get("name", ""))
        bldg_counts[bn] = bldg_counts.get(bn, 0) + 1
        if b.get("under_attack"):
            under_attack_bldgs.append({"id": b["id"], "name": bn, "x": b["x"], "y": b["y"]})

    # Nearest visible enemy to base
    nearest_enemy = None
    best_d = 9999
    for eu in enemy_units:
        if int(eu.get("side", 0)) == 7:  # ignore sandworm as attack target
            continue
        d = dist_manhattan(bx, by, int(eu.get("x", 0)), int(eu.get("y", 0)))
        if d < best_d:
            best_d = d
            nearest_enemy = {"id": eu["id"], "name": eu.get("name"), "x": eu["x"], "y": eu["y"], "dist_to_base": d}

    # Priority enemy buildings (CY > Refinery > Heavy/Light Factory > Barracks > others)
    prio_rank = {"CONSTRUCTION_YARD": 1, "REFINERY": 2, "HEAVY_FACTORY": 3, "LIGHT_FACTORY": 4, "STARPORT": 5, "BARRACKS": 6}
    prio_bldgs = sorted(
        enemy_bldgs,
        key=lambda b: (prio_rank.get(str(b.get("name", "")), 9), dist_manhattan(bx, by, int(b["x"]), int(b["y"]))),
    )[:5]

    return {
        "power_margin": int(eco.get("power_generated", 0)) - int(eco.get("power_consumed", 0)),
        "harvesters": harvesters,
        "total_combat_units": total_combat,
        "idle_combat_ids": idle_combat[:20],
        "idle_scout_ids": idle_scouts[:4],
        "own_building_counts": bldg_counts,
        "base_under_attack": under_attack_bldgs,
        "nearest_enemy_to_base": nearest_enemy,
        "priority_enemy_buildings": [
            {"id": b["id"], "name": b.get("name"), "x": b["x"], "y": b["y"], "hp": b.get("hp")}
            for b in prio_bldgs
        ],
    }


def tactical_aide_actions(obs: dict[str, Any]) -> list[dict[str, Any]]:
    """Fast local reflex layer: handles MCV deploy, ready building placement, repair, and immediate base defense."""
    acts: list[dict[str, Any]] = []
    bx, by = (obs.get("base_center") or [32, 32])[:2]
    own_bldgs = obs.get("own_buildings", [])
    own_units = obs.get("own_units", [])
    eco = obs.get("economy", {})

    # 1. Auto-deploy MCV if no Construction Yard exists; scatter blockers around it
    has_cy = any(str(b.get("name", "")) == "CONSTRUCTION_YARD" for b in own_bldgs)
    if not has_cy:
        for u in own_units:
            if int(u.get("behavior", 0)) == 6:  # MCV
                mx, my = int(u["x"]), int(u["y"])
                blockers = [
                    int(o["id"]) for o in own_units
                    if o["id"] != u["id"] and abs(int(o["x"]) - mx) <= 2 and abs(int(o["y"]) - my) <= 2
                ]
                if blockers:
                    acts.append({"op": "scatter", "unit_ids": blockers[:12]})
                acts.append({"op": "deploy", "unit_id": int(u["id"])})
                break

    # 2. Auto-place any completed building immediately so construction queue never stalls
    bq = obs.get("building_queue") or {}
    if bq.get("active") and bq.get("ready"):
        bt = int(bq.get("type", -1))
        bname = str(bq.get("name", "")).upper()
        if "REFINERY" in bname:
            prefer = "spice"
        elif any(k in bname for k in ("TURRET", "FACTORY", "BARRACKS")):
            prefer = "front"
        else:
            prefer = "base"
        if bt >= 0:
            acts.append({"op": "place_building", "type": bt, "prefer": prefer})

    # 3. Auto-repair damaged critical buildings when cash allows
    if int(eco.get("total_credits", 0)) >= 400:
        for b in own_bldgs:
            hp, mhp = int(b.get("hp", 0)), int(b.get("max_hp", 1))
            if not b.get("repairing") and mhp > 0 and hp * 100 < mhp * 65:
                acts.append({"op": "repair_building", "building_id": int(b["id"])})
                break

    # 4. Immediate reflex defense if enemy units are right inside our base (dist <= 12)
    intruders = [
        eu for eu in obs.get("visible_enemy_units", [])
        if int(eu.get("side", 0)) != 7 and dist_manhattan(bx, by, int(eu["x"]), int(eu["y"])) <= 12
    ]
    if intruders:
        intruders.sort(key=lambda eu: dist_manhattan(bx, by, int(eu["x"]), int(eu["y"])))
        defenders = [
            int(u["id"]) for u in own_units
            if int(u.get("behavior", 0)) not in (1, 2, 6)
            and u.get("state") == "idle"
            and dist_manhattan(bx, by, int(u["x"]), int(u["y"])) <= 18
        ]
        if defenders:
            acts.append({"op": "attack_unit", "unit_ids": defenders[:16], "target_id": int(intruders[0]["id"])})

    return acts


def compact_observation(obs: dict[str, Any], history: list[str], known_enemy_bases: list[list[int]]) -> str:
    # Trim very large unit lists if a late-game match has >50 units so token usage stays tiny.
    trimmed = dict(obs)
    trimmed["tactical_summary"] = build_tactical_summary(obs)
    if len(trimmed.get("own_units", [])) > 40:
        trimmed["own_units"] = trimmed["own_units"][:40]
    if len(trimmed.get("visible_enemy_units", [])) > 30:
        trimmed["visible_enemy_units"] = trimmed["visible_enemy_units"][:30]
    if known_enemy_bases:
        trimmed["remembered_enemy_base_coords"] = known_enemy_bases[-4:]
    if history:
        trimmed["recent_commander_log"] = history[-25:]
    return json.dumps(trimmed, separators=(",", ":"))


def sanitize_actions(actions: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """Prevent accidental ground-shooting: convert any hallucinated attack_pos into a move order."""
    out: list[dict[str, Any]] = []
    for act in actions:
        if not isinstance(act, dict):
            continue
        if act.get("op") == "attack_pos":
            fixed = dict(act)
            fixed["op"] = "move"
            out.append(fixed)
        else:
            out.append(act)
    return out


def load_saved_env() -> None:
    """Load KEY=VALUE pairs from ./.env or ~/.dune2000_ai.env into os.environ (without overwriting existing vars)."""
    candidates = [
        os.path.join(os.getcwd(), ".env"),
        os.path.expanduser("~/.dune2000_ai.env"),
    ]
    for path in candidates:
        if not os.path.isfile(path):
            continue
        try:
            with open(path, "r", encoding="utf-8") as f:
                for raw in f:
                    line = raw.strip()
                    if not line or line.startswith("#") or "=" not in line:
                        continue
                    k, v = line.split("=", 1)
                    k = k.strip()
                    v = v.strip().strip('"').strip("'")
                    if k and v and k not in os.environ:
                        os.environ[k] = v
        except OSError:
            pass


def prompt_and_save_gemini_key() -> str:
    """Interactive first-run helper when no API key is configured."""
    if not sys.stdin.isatty():
        return ""
    print("未检测到 API Key。请粘贴你的 Gemini API Key（只填一次，将自动保存到 ~/.dune2000_ai.env）：", flush=True)
    try:
        key = input("GEMINI_API_KEY = ").strip().strip('"').strip("'")
    except (EOFError, KeyboardInterrupt):
        return ""
    if not key:
        return ""
    env_path = os.path.expanduser("~/.dune2000_ai.env")
    try:
        with open(env_path, "a", encoding="utf-8") as f:
            f.write(f"GEMINI_API_KEY={key}\n")
        os.chmod(env_path, 0o600)
        print(f"[Commander] 已保存 Key 到 {env_path}（权限 600），下次无需再输入。", flush=True)
    except OSError as e:
        print(f"[Commander] 警告：保存 Key 失败 ({e})，本次仍继续运行。", flush=True)
    os.environ["GEMINI_API_KEY"] = key
    return key


def main() -> int:
    load_saved_env()
    ap = argparse.ArgumentParser(description="Gemini / Claude / OpenAI-compatible LLM Commander for Dune 2000")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=27910)
    ap.add_argument("--side", type=int, default=1, help="Side index to command (0..7)")
    ap.add_argument(
        "--provider",
        default="auto",
        choices=["auto", "gemini", "claude", "openai"],
        help="LLM backend (auto detects from --openai-base or API key env vars)",
    )
    ap.add_argument("--model", default="", help="Model name (defaults: gemini-3-flash-preview / claude-sonnet-4-5 / gpt-4o-mini)")
    ap.add_argument("--openai-base", default="", help="OpenAI-compatible base URL (e.g. http://localhost:11434/v1)")
    ap.add_argument("--anthropic-base", default="https://api.anthropic.com", help="Anthropic API base URL")
    ap.add_argument("--interval", type=float, default=2.5, help="Seconds between decisions in live mode")
    ap.add_argument("--step-ticks", type=int, default=0, help="If >0 and engine is in --ai-headless, advance N ticks per turn")
    ap.add_argument("--max-turns", type=int, default=0, help="Stop after N turns (0 = until game over)")
    ap.add_argument("--chat", action="store_true", help="Send AI's short tactical quips to the in-game HUD")
    args = ap.parse_args()

    provider = args.provider
    if provider == "auto":
        if args.openai_base:
            provider = "openai"
        elif os.environ.get("GEMINI_API_KEY"):
            provider = "gemini"
        elif os.environ.get("ANTHROPIC_API_KEY"):
            provider = "claude"
        elif os.environ.get("OPENAI_API_KEY"):
            provider = "openai"
        else:
            if prompt_and_save_gemini_key():
                provider = "gemini"
            else:
                print(
                    "Error: set GEMINI_API_KEY, ANTHROPIC_API_KEY, or OPENAI_API_KEY (or pass --provider / --openai-base).",
                    file=sys.stderr,
                )
                return 2

    if provider == "gemini":
        api_key = os.environ.get("GEMINI_API_KEY", "")
        model = args.model or "gemini-3-flash-preview"
        if not api_key:
            print("Error: set GEMINI_API_KEY for --provider gemini.", file=sys.stderr)
            return 2
    elif provider == "claude":
        api_key = os.environ.get("ANTHROPIC_API_KEY", "")
        model = args.model or "claude-sonnet-4-5"
        if not api_key:
            print("Error: set ANTHROPIC_API_KEY for --provider claude.", file=sys.stderr)
            return 2
    else:
        api_key = os.environ.get("OPENAI_API_KEY", "")
        model = args.model or "gpt-4o-mini"
        if not args.openai_base:
            args.openai_base = "https://api.openai.com/v1"

    print(f"[Commander] Provider={provider} model={model} side={args.side}", flush=True)

    # Wait until the game opens the AI bridge (lets the user start this terminal first, then launch the fullscreen app)
    cli = D2kBridgeClient(args.host, args.port)
    announced_wait = False
    while True:
        try:
            cli.connect()
            info = cli.ping()
            print(f"[Commander] Connected to {args.host}:{args.port} | {info}", flush=True)
            break
        except OSError:
            if not announced_wait:
                print(
                    f"[Commander] Waiting for Dune 2000 AI bridge on {args.host}:{args.port} "
                    f"(start a Skirmish match with LLM AI enabled; Ctrl+C to quit)...",
                    flush=True,
                )
                announced_wait = True
            time.sleep(1.0)

    turn = 0
    history: list[str] = []
    known_enemy_bases: list[list[int]] = []
    try:
        while True:
            if args.max_turns > 0 and turn >= args.max_turns:
                break
            obs = cli.observe(args.side)
            if not obs.get("ok"):
                print(f"[Commander] observe error: {obs}", flush=True)
                time.sleep(1.0)
                continue
            if obs.get("outcome") != "playing" or not obs.get("side_alive"):
                print(f"[Commander] Match ended at tick {obs.get('tick')}: outcome={obs.get('outcome')} alive={obs.get('side_alive')}", flush=True)
                break

            # Remember discovered enemy building coordinates across turns
            for eb in obs.get("visible_enemy_buildings", []):
                pt = [int(eb.get("x", 0)), int(eb.get("y", 0))]
                if all(abs(pt[0] - p[0]) + abs(pt[1] - p[1]) > 8 for p in known_enemy_bases):
                    known_enemy_bases.append(pt)

            # Run fast local tactical reflexes immediately (MCV deploy, ready building placement, base defense)
            reflex_acts = tactical_aide_actions(obs)
            if reflex_acts:
                cli.issue_orders(args.side, reflex_acts)

            turn += 1
            obs_text = compact_observation(obs, history, known_enemy_bases)
            t0 = time.monotonic()
            try:
                if provider == "gemini":
                    try:
                        raw = call_gemini(api_key, model, obs_text)
                    except urllib.error.HTTPError as e:
                        if e.code == 503 and model != "gemini-3.5-flash-lite":
                            raw = call_gemini(api_key, "gemini-3.5-flash-lite", obs_text)
                        else:
                            raise
                elif provider == "claude":
                    raw = call_claude(args.anthropic_base, api_key, model, obs_text)
                else:
                    raw = call_openai_compat(args.openai_base, api_key, model, obs_text)
            except urllib.error.HTTPError as e:
                detail = ""
                try:
                    detail = e.read().decode("utf-8", errors="replace")[:240]
                except Exception:
                    pass
                print(f"[Commander] LLM HTTP {e.code}: {detail}", flush=True)
                time.sleep(3.0)
                continue
            except (urllib.error.URLError, TimeoutError, OSError) as e:
                print(f"[Commander] LLM API error: {e}", flush=True)
                time.sleep(2.0)
                continue
            dt = time.monotonic() - t0
            plan = extract_json(raw)
            raw_actions = plan.get("actions") if isinstance(plan.get("actions"), list) else []
            actions = sanitize_actions(raw_actions)
            thought = str(plan.get("thought", ""))
            quip = str(plan.get("chat", "")).strip()

            res = cli.issue_orders(args.side, actions) if actions else {"ok": True, "accepted": 0, "rejected": 0}
            if args.chat and quip:
                cli.chat(args.side, quip)

            act_ops = ",".join(str(a.get("op", "?")) for a in actions[:6])
            history.append(f"t={obs.get('tick')}: {thought[:100]} [{act_ops}]")
            if len(history) > 60:
                history = history[-60:]

            eco = obs.get("economy", {})
            print(
                f"[Turn {turn:03d} | tick={obs.get('tick')} | {dt:.2f}s | cash={eco.get('total_credits')} "
                f"pwr={eco.get('power_generated')}/{eco.get('power_consumed')} "
                f"bldg={len(obs.get('own_buildings', []))} unit={len(obs.get('own_units', []))} "
                f"enemy={len(obs.get('visible_enemy_units', []))}+{len(obs.get('visible_enemy_buildings', []))}] "
                f"act={res.get('accepted')}/{len(actions)} | {thought}",
                flush=True,
            )

            if args.step_ticks > 0:
                step_res = cli.step(args.step_ticks)
                if not step_res.get("ok"):
                    print(f"[Commander] step error: {step_res}", flush=True)
                    break
            else:
                sleep_left = max(0.2, args.interval - dt)
                time.sleep(sleep_left)
    finally:
        cli.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
