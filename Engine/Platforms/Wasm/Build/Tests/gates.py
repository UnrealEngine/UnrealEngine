"""Runs every readability and test gate for Build/Web and Build/Tools. Exit 0 only if all pass.

Tool locations come from UE_WASM_NODE_MODULES and UE_WASM_PYTHON so the same script runs on a dev machine and in CI.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path

BUILD = Path(__file__).resolve().parents[1]
WEB = BUILD / "Web"
TOOLS = BUILD / "Tools"
TESTS = BUILD / "Tests"
NODE_MODULES = Path(os.environ.get("UE_WASM_NODE_MODULES", BUILD.parent / "node_modules"))
PYTHON = os.environ.get("UE_WASM_PYTHON", sys.executable)
TICKET_ID = re.compile(r"\bUE-\d{5,}\b")
TS_TARGETS = ("shared", "page", "service-worker")
SCANNED_SUFFIXES = {".ts", ".js", ".mjs", ".py", ".json", ".html", ".css", ".md"}


def node_bin(name: str) -> str:
    return str(NODE_MODULES / ".bin" / name)


def run(cmd: list[str], cwd: Path) -> bool:
    return subprocess.run(cmd, cwd=cwd, check=False).returncode == 0


def no_ticket_ids() -> bool:
    """The source goes public: ticket ids belong in CL descriptions, not in files."""
    hits = [
        f"{path.relative_to(BUILD)}:{n}"
        for root in (WEB, TOOLS, TESTS)
        for path in root.rglob("*")
        if path.suffix in SCANNED_SUFFIXES and "node_modules" not in path.parts
        for n, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1)
        if TICKET_ID.search(line)
    ]
    for hit in hits:
        print(f"ticket id in source: {hit}")
    return not hits


GATES: list[tuple[str, Callable[[], bool]]] = [
    ("contract is generated", lambda: run([PYTHON, "-m", "uewasm", "contract", "--check"], TOOLS)),
    *[(f"tsc {t}", (lambda t=t: run([node_bin("tsc"), "-p", f"{t}/tsconfig.json"], WEB))) for t in TS_TARGETS],
    ("tsc tests", lambda: run([node_bin("tsc"), "-p", "tsconfig.json"], TESTS / "web")),
    ("tsc sw tests", lambda: run([node_bin("tsc"), "-p", "tsconfig.json"], TESTS / "web" / "sw")),
    ("tsc link", lambda: run([node_bin("tsc"), "-p", "tsconfig.json"], BUILD / "Link")),
    ("eslint", lambda: run([node_bin("eslint"), "."], WEB)),
    ("prettier", lambda: run([node_bin("prettier"), "--check", "."], WEB)),
    ("ruff", lambda: run([PYTHON, "-m", "ruff", "check", "uewasm", "../Tests"], TOOLS)),
    ("ruff format", lambda: run([PYTHON, "-m", "ruff", "format", "--check", "uewasm", "../Tests"], TOOLS)),
    # pyright resolves imports in the interpreter on PATH unless told; the other Python gates run under PYTHON
    ("pyright", lambda: run([PYTHON, "-m", "pyright", "--pythonpath", PYTHON], TOOLS)),
    ("node tests", lambda: run(["node", "--test", "web/**/*.test.ts"], TESTS)),
    ("pytest", lambda: run([PYTHON, "-m", "pytest", "-q", str(TESTS / "tools")], TOOLS)),
    ("no ticket ids", no_ticket_ids),
]


def main() -> int:
    failed = [name for name, gate in GATES if not gate()]
    for name, _ in GATES:
        print(f"{'FAIL' if name in failed else 'ok  '} {name}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
