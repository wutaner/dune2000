#!/usr/bin/env python3
"""Lightweight NDJSON TCP client + CLI for the Dune 2000 AI Bridge (127.0.0.1:27910)."""

from __future__ import annotations

import argparse
import json
import socket
import sys
from typing import Any


class D2kBridgeClient:
    def __init__(self, host: str = "127.0.0.1", port: int = 27910, timeout: float = 15.0) -> None:
        self.host = host
        self.port = port
        self.timeout = timeout
        self._sock: socket.socket | None = None
        self._file = None

    def connect(self) -> None:
        self.close()
        s = socket.create_connection((self.host, self.port), timeout=self.timeout)
        s.settimeout(self.timeout)
        self._sock = s
        self._file = s.makefile("rwb", buffering=0)

    def close(self) -> None:
        if self._file is not None:
            try:
                self._file.close()
            except OSError:
                pass
            self._file = None
        if self._sock is not None:
            try:
                self._sock.close()
            except OSError:
                pass
            self._sock = None

    def __enter__(self) -> "D2kBridgeClient":
        self.connect()
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def request(self, payload: dict[str, Any]) -> dict[str, Any]:
        if self._sock is None or self._file is None:
            self.connect()
        assert self._sock is not None and self._file is not None
        line = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")
        self._sock.sendall(line)
        resp = self._file.readline()
        if not resp:
            raise ConnectionError("Bridge closed connection")
        return json.loads(resp.decode("utf-8"))

    def ping(self) -> dict[str, Any]:
        return self.request({"cmd": "ping"})

    def observe(self, side: int) -> dict[str, Any]:
        return self.request({"cmd": "observe", "side": side})

    def find_build_spots(self, side: int, building_type: int, prefer: str = "base", limit: int = 8) -> dict[str, Any]:
        return self.request({
            "cmd": "find_build_spots",
            "side": side,
            "building_type": building_type,
            "prefer": prefer,
            "limit": limit,
        })

    def issue_orders(self, side: int, actions: list[dict[str, Any]]) -> dict[str, Any]:
        return self.request({"cmd": "orders", "side": side, "actions": actions})

    def chat(self, side: int, text: str) -> dict[str, Any]:
        return self.request({"cmd": "chat", "side": side, "text": text})

    def step(self, ticks: int = 50) -> dict[str, Any]:
        return self.request({"cmd": "step", "ticks": ticks})

    def dump_screen(self, path: str) -> dict[str, Any]:
        return self.request({"cmd": "dump_screen", "path": path})


def main() -> int:
    ap = argparse.ArgumentParser(description="CLI client for Dune 2000 AI Bridge")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=27910)
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("ping")

    p_obs = sub.add_parser("observe")
    p_obs.add_argument("--side", type=int, default=0)

    p_spots = sub.add_parser("spots")
    p_spots.add_argument("--side", type=int, default=0)
    p_spots.add_argument("--type", type=int, required=True)
    p_spots.add_argument("--prefer", default="base", choices=["base", "spice", "front"])

    p_ord = sub.add_parser("orders")
    p_ord.add_argument("--side", type=int, default=0)
    p_ord.add_argument("--json", required=True, help="JSON array of action objects")

    p_step = sub.add_parser("step")
    p_step.add_argument("--ticks", type=int, default=50)

    p_chat = sub.add_parser("chat")
    p_chat.add_argument("--side", type=int, default=0)
    p_chat.add_argument("text")

    p_dump = sub.add_parser("dump")
    p_dump.add_argument("path")

    args = ap.parse_args()
    with D2kBridgeClient(args.host, args.port) as cli:
        if args.cmd == "ping":
            res = cli.ping()
        elif args.cmd == "observe":
            res = cli.observe(args.side)
        elif args.cmd == "spots":
            res = cli.find_build_spots(args.side, args.type, args.prefer)
        elif args.cmd == "orders":
            res = cli.issue_orders(args.side, json.loads(args.json))
        elif args.cmd == "step":
            res = cli.step(args.ticks)
        elif args.cmd == "chat":
            res = cli.chat(args.side, args.text)
        elif args.cmd == "dump":
            res = cli.dump_screen(args.path)
        else:
            return 2
    print(json.dumps(res, ensure_ascii=False, indent=2))
    return 0 if res.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main())
