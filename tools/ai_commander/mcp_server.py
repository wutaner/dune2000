#!/usr/bin/env python3
"""Zero-dependency stdio MCP Server for Dune 2000 AI Bridge.

Lets any MCP client (Antigravity, Claude Code, Gemini CLI, Cursor) directly observe
the battlefield (strictly fog-of-war filtered) and issue real RTS orders.

Configure in MCP client:
  command: uv
  args: ["run", "python", "/path/to/mac-dune/tools/ai_commander/mcp_server.py", "--port", "27910"]
"""

from __future__ import annotations

import argparse
import json
import sys
from typing import Any

from bridge_client import D2kBridgeClient

TOOLS = [
    {
        "name": "d2k_ping",
        "description": "Check Dune 2000 engine status, current tick, map size, and controlled sides.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "d2k_observe",
        "description": "Get fog-of-war-filtered battlefield state for a controlled side (economy, queues, own buildings/units, visible enemies, known spice, scout targets).",
        "inputSchema": {
            "type": "object",
            "properties": {"side": {"type": "integer", "description": "Side index (0..7)"}},
            "required": ["side"],
        },
    },
    {
        "name": "d2k_find_build_spots",
        "description": "Find valid tile coordinates where a building_type can legally be placed.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "side": {"type": "integer"},
                "building_type": {"type": "integer"},
                "prefer": {"type": "string", "enum": ["base", "spice", "front"], "default": "base"},
            },
            "required": ["side", "building_type"],
        },
    },
    {
        "name": "d2k_issue_orders",
        "description": "Submit a batch of RTS orders for a controlled side. Ops: deploy, start_building, cancel_building, place_building, upgrade_building, train_unit, cancel_unit, move, attack_pos, attack_unit, attack_building, guard, stop, scatter, retreat, harvester_return, sell_building, repair_building, special_weapon.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "side": {"type": "integer"},
                "actions": {"type": "array", "items": {"type": "object"}},
            },
            "required": ["side", "actions"],
        },
    },
    {
        "name": "d2k_step",
        "description": "Advance simulation by N ticks (only works when engine was launched with --ai-headless).",
        "inputSchema": {
            "type": "object",
            "properties": {"ticks": {"type": "integer", "default": 50, "minimum": 1, "maximum": 600}},
        },
    },
    {
        "name": "d2k_chat",
        "description": "Display a short tactical message or taunt on the in-game HUD.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "side": {"type": "integer"},
                "text": {"type": "string"},
            },
            "required": ["side", "text"],
        },
    },
    {
        "name": "d2k_dump_screen",
        "description": "Save a battlefield screenshot (.ppm) in --ai-headless mode.",
        "inputSchema": {
            "type": "object",
            "properties": {"path": {"type": "string"}},
            "required": ["path"],
        },
    },
]


def send_msg(obj: dict[str, Any]) -> None:
    sys.stdout.write(json.dumps(obj, separators=(",", ":")) + "\n")
    sys.stdout.flush()


def handle_tool_call(cli: D2kBridgeClient, name: str, args: dict[str, Any]) -> dict[str, Any]:
    if name == "d2k_ping":
        return cli.ping()
    if name == "d2k_observe":
        return cli.observe(int(args["side"]))
    if name == "d2k_find_build_spots":
        return cli.find_build_spots(int(args["side"]), int(args["building_type"]), str(args.get("prefer", "base")))
    if name == "d2k_issue_orders":
        return cli.issue_orders(int(args["side"]), list(args.get("actions", [])))
    if name == "d2k_step":
        return cli.step(int(args.get("ticks", 50)))
    if name == "d2k_chat":
        return cli.chat(int(args["side"]), str(args.get("text", "")))
    if name == "d2k_dump_screen":
        return cli.dump_screen(str(args["path"]))
    return {"ok": False, "error": f"unknown_tool:{name}"}


def main() -> int:
    ap = argparse.ArgumentParser(description="MCP stdio server for Dune 2000 AI Bridge")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=27910)
    args = ap.parse_args()

    cli = D2kBridgeClient(args.host, args.port)
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            req = json.loads(line)
        except json.JSONDecodeError:
            continue
        req_id = req.get("id")
        method = req.get("method", "")
        params = req.get("params") or {}

        if method == "initialize":
            send_msg({
                "jsonrpc": "2.0",
                "id": req_id,
                "result": {
                    "protocolVersion": "2024-11-05",
                    "capabilities": {"tools": {}},
                    "serverInfo": {"name": "d2k-ai-bridge", "version": "1.5.0"},
                },
            })
        elif method == "notifications/initialized":
            continue
        elif method == "tools/list":
            send_msg({"jsonrpc": "2.0", "id": req_id, "result": {"tools": TOOLS}})
        elif method == "tools/call":
            tname = params.get("name", "")
            targs = params.get("arguments") or {}
            try:
                res = handle_tool_call(cli, tname, targs)
                send_msg({
                    "jsonrpc": "2.0",
                    "id": req_id,
                    "result": {
                        "content": [{"type": "text", "text": json.dumps(res, ensure_ascii=False)}],
                        "isError": not res.get("ok", False),
                    },
                })
            except Exception as e:
                send_msg({
                    "jsonrpc": "2.0",
                    "id": req_id,
                    "result": {
                        "content": [{"type": "text", "text": json.dumps({"ok": False, "error": str(e)})}],
                        "isError": True,
                    },
                })
        elif req_id is not None:
            send_msg({
                "jsonrpc": "2.0",
                "id": req_id,
                "error": {"code": -32601, "message": f"Method not found: {method}"},
            })
    cli.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
