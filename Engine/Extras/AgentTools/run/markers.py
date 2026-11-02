"""The UE run marker contract (UE 5.9, PLAN.md 2.10): one parser for native runs, web runs and every tool that reads them.

Console lines (anywhere in a line, so a UE log prefix such as `[2026.11.01-01.02.03:456][ 12]LogRun: Display: ` or the
harness's own `[   12.345] log: ` stamp may precede them):

  UE_RUN BOOT <phase> <ms>    phases: page, wasm_compiled, runtime_ready (page, web only), engine_preinit, engine_init,
                              map_loaded, first_frame, ready; more phases are kept by name
  UE_RUN READY [<ms>]         the process is ready for its work (interactive, a commandlet's work started)
  UE_RUN DONE <code>          the run is over; <code> is the exit code (taxonomy below)
  UE_RUN CONFIG <json>        effective build and switches, one JSON object on one line (the last one wins)
  UE_RUN ERROR <json|text>    a run-ending or run-failing error the process knows about
  UE_RUN <WORD> [fields]      any other upper-case word: a project event (kept in order in result.json `events`)

Every marker may end with ` t=<ms>`: the process's own clock, ms since the run's origin (navigation start on the web,
process start natively). Without it the harness's line stamp is used.

Aliases kept for one release (PLAN.md 2.10, C-9), mapped onto the names above:
  FNAD_BOOT, UE_BOOT -> BOOT;  FNAD_INTERACTIVE, HARNESS READY, LOADING_READY -> READY;  HARNESS EXIT -> DONE;
  FNAD_CONFIG -> CONFIG;  FNAD_<WORD> -> the event <WORD> (FNAD_STUB -> STUB);  LOADTIME <name> <ms> (Excavator's page marks)
  -> BOOT page / runtime_ready when no BOOT line names them.
Page-side lines the harness also counts: `HARNESS ABORT <text>`, `HARNESS SHOT <name>`, `WEBGPU ERROR <text>`,
`WEBSMOKE PASS|FAIL`, `WEBGPUHELLO PASS|FAIL`, `RUNTIMETEST PASS|FAIL`
(the HTML5 test programs).

Exit codes (2.10): 0 ok, 1 error, 3 fatal or crash, 124 timeout, 125 no progress (dead), 126 hang, 130 killed.
The harness tools add 2 for a setup error of their own (no stage, bad arguments), which never comes from a run.
"""

from __future__ import annotations

import json
import re

EXIT_OK, EXIT_ERROR, EXIT_SETUP, EXIT_CRASH = 0, 1, 2, 3
EXIT_TIMEOUT, EXIT_DEAD, EXIT_HANG, EXIT_KILLED = 124, 125, 126, 130
EXIT_NAMES = {0: "ok", 1: "error", 2: "harness setup error", 3: "fatal or crash", 124: "timeout", 125: "no progress",
              126: "hang", 130: "killed"}

BOOT_PHASES = ("page", "wasm_compiled", "runtime_ready", "engine_preinit", "engine_init", "map_load_start", "map_loaded",
               "first_frame", "ready")
CONSOLE_TIME = re.compile(r"^\[\s*([\d.]+)\]")
T_FIELD = re.compile(r"\st=(-?[\d.]+)\s*$")
LOADTIME = re.compile(r"LOADTIME (\w+) (\d+)")

# Canonical lines: UE_RUN <KIND> <rest>
_UE_RUN = re.compile(r"\bUE_RUN ([A-Z][A-Z0-9_]*)\b ?(.*)$")
# Legacy spellings: (regex, canonical kind or None for "the captured word is the kind")
_LEGACY = [  # (regex, canonical kind, the spelling result.json's warning names)
    (re.compile(r"\b(FNAD_BOOT|UE_BOOT) ?(.*)$"), "BOOT", None),
    (re.compile(r"\b(FNAD_INTERACTIVE) ?(.*)$"), "READY", None),
    (re.compile(r"\b(HARNESS READY) ?(.*)$"), "READY", None),
    (re.compile(r"\b(LOADING_READY)\b ?(.*)$"), "READY", None),
    (re.compile(r"\b(HARNESS EXIT) ?(.*)$"), "DONE", None),
    (re.compile(r"\b(FNAD_CONFIG) (\{.*\})\s*$"), "CONFIG", None),
]
_FNAD_EVENT = re.compile(r"\bFNAD_([A-Z][A-Z0-9_]*)\b ?(.*)$")
# Page and RHI lines that are not markers of the process but decide a run
PAGE_LINE = re.compile(r"(HARNESS (?:SHOT|ABORT|MEM)|WEBGPU ERROR|(?:WEBSMOKE|WEBGPUHELLO|RUNTIMETEST) (?:PASS|FAIL))\b ?(.*)$")
# What run_page.py and native_run.py watch live (the run ends on DONE; READY starts --stop-after-ready timers)
LIVE = re.compile(r"(UE_RUN (?:READY|DONE|ERROR|BOOT)|HARNESS (?:READY|SHOT|EXIT|ABORT)|LOADING_READY|FNAD_INTERACTIVE"
                  r"|WEBGPU ERROR|(?:WEBSMOKE|WEBGPUHELLO|RUNTIMETEST) (?:PASS|FAIL))\b ?(.*)")


def split_t(rest: str) -> tuple[str, float | None]:
    """Strip a trailing ` t=<ms>` field; return (rest, ms or None)."""
    found = T_FIELD.search(" " + rest)
    if not found:
        return rest.strip(), None
    return rest[: len(rest) - len(found.group(0)) + 1].strip(), float(found.group(1))


def classify(line: str) -> tuple[str, str, str] | None:
    """(kind, rest, spelling) for a marker line, else None. spelling is 'ue_run' or the legacy name that matched."""
    found = _UE_RUN.search(line)
    if found:
        return found.group(1), found.group(2), "ue_run"
    for pattern, kind, _ in _LEGACY:
        found = pattern.search(line)
        if found:
            return kind, found.group(2), found.group(1)  # the spelling is the legacy name itself
    found = _FNAD_EVENT.search(line)
    if found:
        return found.group(1), found.group(2), "fnad"
    return None


def _number(text: str) -> float | None:
    try:
        return float(text)
    except (TypeError, ValueError):
        return None


def parse(text: str, offset: float | None) -> list[dict]:
    """Every marker in order: {kind, fields, t, spelling}. t is seconds since the run's origin: the marker's t= field, else
    the BOOT/READY <ms> field, else the harness line stamp minus `offset` (None when neither is known)."""
    out = []
    for line in text.splitlines():
        hit = classify(line)
        if hit is None:
            continue
        kind, rest, spelling = hit
        rest, game_ms = split_t(rest)
        fields: list = rest.split() if rest else []
        when = None
        if kind == "BOOT":
            if len(fields) < 2 or _number(fields[1]) is None:
                continue  # malformed: the line stays in console.log, it is not counted
            fields = [fields[0], float(fields[1])]
            when = fields[1] / 1000
        elif kind == "READY":
            ms = _number(fields[0]) if fields else None
            fields = [ms] if ms is not None else []
            when = ms / 1000 if ms is not None else None
        elif kind == "DONE":
            code = _number(fields[0]) if fields else None
            fields = [int(code) if code is not None else 1]
        elif kind in ("CONFIG", "ERROR"):
            try:
                fields = [json.loads(rest)] if rest.startswith(("{", "[")) else [rest]
            except json.JSONDecodeError:
                fields = [{"unparsed": rest[:2000]}]
        if game_ms is not None:
            when = game_ms / 1000
        if when is None:
            stamp = CONSOLE_TIME.match(line)
            if stamp and offset is not None:
                when = float(stamp.group(1)) - offset
        out.append({"kind": kind, "fields": fields, "t": None if when is None else round(when, 3), "spelling": spelling})
    return out


def console_origin(console: str) -> float | None:
    """The harness clock (s) at the run's origin: the page's `BOOT page` mark (or Excavator's LOADTIME page) on the web;
    native consoles start with a `[native]` launch line stamped 0."""
    for line in console.splitlines():
        stamp = CONSOLE_TIME.match(line)
        if not stamp:
            continue
        found = LOADTIME.search(line)
        if found and found.group(1) == "page":
            return float(stamp.group(1)) - int(found.group(2)) / 1000
        hit = classify(line)
        if hit and hit[0] == "BOOT":
            rest, _ = split_t(hit[1])
            parts = rest.split()
            if len(parts) >= 2 and parts[0] == "page" and _number(parts[1]) is not None:
                return float(stamp.group(1)) - float(parts[1]) / 1000
    return 0.0 if "[native]" in console[:4000] else None


def milestones(found: list[dict], console: str) -> dict:
    """markers_s for result.json: boot phases (s), ready, done, the page's LOADTIME marks, and every event's first time."""
    loadtime = {name: int(ms) for name, ms in LOADTIME.findall(console)}
    ready = next((m["t"] for m in found if m["kind"] == "READY"), None)
    boot: dict = {}
    # A run can load several maps (an entry map, then the real one): each phase is its last mark before READY
    for m in found:
        if m["kind"] != "BOOT":
            continue
        phase = m["fields"][0]
        if phase not in boot or ready is None or (m["t"] is not None and m["t"] <= ready):
            boot[phase] = m["t"]
    for name, page_name in (("page", "page"), ("runtime_ready", "runtime")):  # Excavator's page marks stand in
        if boot.get(name) is None and page_name in loadtime:
            boot[name] = loadtime[page_name] / 1000
    if ready is None and boot.get("ready") is not None:
        ready = boot["ready"]
    done = next((m for m in found if m["kind"] == "DONE"), None)
    events: dict = {}
    for m in found:
        if m["kind"] not in ("BOOT", "READY", "DONE", "CONFIG", "ERROR"):
            events.setdefault(m["kind"].lower(), m["t"])
    return {"boot": {phase: boot.get(phase) for phase in BOOT_PHASES} | {k: v for k, v in boot.items() if k not in BOOT_PHASES},
            "ready": ready, "interactive": ready,  # interactive: the large-game web port's and Excavator's name for READY, kept for their readers
            "done": done["t"] if done else None, "done_code": done["fields"][0] if done else None,
            "first_event_s": events, "loadtime_ms": loadtime}


def last_config(found: list[dict]) -> dict | None:
    configs = [m["fields"][0] for m in found if m["kind"] == "CONFIG" and m["fields"]]
    if not configs:
        return None
    return configs[-1] if isinstance(configs[-1], dict) else {"unparsed": str(configs[-1])[:2000]}


def errors(found: list[dict]) -> list:
    return [m["fields"][0] if m["fields"] else None for m in found if m["kind"] == "ERROR"]


def stub_hits(found: list[dict]) -> dict[str, int]:
    stubs: dict[str, int] = {}
    for m in found:
        if m["kind"] == "STUB":
            name = m["fields"][0] if m["fields"] else "?"
            stubs[name] = stubs.get(name, 0) + 1
    return stubs


def selftest() -> int:
    text = "\n".join([
        "[    0.100] log: LOADTIME page 40",
        "[    0.500] log: UE_RUN BOOT wasm_compiled 480",
        "[    1.000] log: LogFNAd: Display: FNAD_BOOT engine_init 900 t=905",
        '[    1.100] log: UE_RUN CONFIG {"build_config": "Development", "map": "/Game/Web/Web_Empty"}',
        "[    2.000] log: UE_RUN READY 1950",
        "[    2.500] log: UE_RUN STUB FFoo::Bar",
        "[    2.600] log: FNAD_STUB FFoo::Bar",
        "[    3.000] log: UE_RUN DONE 0",
        "[    3.100] log: HARNESS EXIT 0",
    ])
    origin = console_origin(text)
    found = parse(text, origin)
    marks = milestones(found, text)
    checks = [
        (abs(origin - 0.06) < 1e-6, f"origin {origin}"),
        (marks["boot"]["wasm_compiled"] == 0.48, f"wasm_compiled {marks['boot']['wasm_compiled']}"),
        (marks["boot"]["engine_init"] == 0.905, f"engine_init (t= wins) {marks['boot']['engine_init']}"),
        (marks["boot"]["page"] == 0.04, f"page from LOADTIME {marks['boot']['page']}"),
        (marks["ready"] == 1.95, f"ready {marks['ready']}"),
        (marks["done_code"] == 0, f"done {marks['done_code']}"),
        (last_config(found)["map"] == "/Game/Web/Web_Empty", "config"),
        (stub_hits(found) == {"FFoo::Bar": 2}, f"stubs {stub_hits(found)}"),
        (sum(1 for m in found if m["kind"] == "DONE") == 2, "DONE and HARNESS EXIT both parsed"),
    ]
    bad = [why for ok, why in checks if not ok]
    print("markers selftest: " + ("PASS" if not bad else "FAIL " + "; ".join(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(selftest())
