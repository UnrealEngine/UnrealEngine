"""Digest of an Unreal Engine log for agents (UE 5.9 AIX-5): what went wrong, in a few lines instead of 100,000.

  python ue_log_digest.py <log> [--baseline <older log>] [--top 20] [--json]

Reads a text log (`[2026.10.31-08.00.00:123][  0]LogCategory: Error: message`, with or without the time prefix), a JSON-lines
log or stdout (-JsonStdOut / agent mode: one {"time", "category", "verbosity", "message", ...} object per line), and the C#
tools' JSON events ({"level": ..., "message": ...}). Prints:
  - distinct errors and warnings, grouped by category and by message with numbers, paths and hex ids folded, each with its
    count and first line number (and the source location when the record carries one);
  - a flood report: the categories with the most lines (one category often hides the real error: a trace category was 69,862
    of 72,283 lines in one large-game web port run);
  - UE_RUN markers and the run result's exit line, when present.
With --baseline, problems that also occur in the baseline log are left out (only new ones are shown).
Exit code: 0 no errors, 1 errors found, 2 usage error. Standard library only.
"""
from __future__ import annotations

import argparse
import collections
import json
import re
import sys
from pathlib import Path

TEXT_LINE = re.compile(r"^(?:\[[^\]]*\]\[\s*\d+\])?\s*(?P<category>Log\w+|\w+):\s*(?:(?P<verbosity>Fatal|Error|Warning|Display|Log|Verbose|VeryVerbose):\s*)?(?P<message>.*)$")
UE_RUN = re.compile(r"\bUE_RUN [A-Z][A-Z0-9_]*\b.*$")
FOLD = [
    (re.compile(r"0x[0-9A-Fa-f]+"), "0x#"),
    (re.compile(r"[A-Za-z]:[\\/][^\s'\"]+"), "<path>"),
    (re.compile(r"/(?:Game|Engine|Script)/[^\s'\"]+"), "<package>"),
    (re.compile(r"\b\d+(?:\.\d+)?\b"), "#"),
]


def fold(message: str) -> str:
    for pattern, repl in FOLD:
        message = pattern.sub(repl, message)
    return message.strip()[:300]


def records(path: Path):
    """(line number, category, verbosity, message, source) for every line that names a category."""
    with open(path, encoding="utf-8", errors="replace") as handle:
        for number, raw in enumerate(handle, 1):
            line = raw.rstrip("\r\n")
            if line.startswith("{"):
                try:
                    obj = json.loads(line)
                except ValueError:
                    obj = None
                if isinstance(obj, dict):
                    verbosity = str(obj.get("verbosity") or obj.get("level") or "Log")
                    verbosity = {"information": "Display", "warning": "Warning", "error": "Error", "critical": "Fatal"}.get(verbosity.lower(), verbosity)
                    source = obj.get("file")
                    if source and obj.get("line"):
                        source = f"{source}:{obj['line']}"
                    # engine JSON records (-JsonStdOut, -JsonLog) carry the category as properties._channel.$text (R4 A16)
                    props = obj.get("properties") if isinstance(obj.get("properties"), dict) else {}
                    channel = props.get("_channel")
                    category = obj.get("category") or (channel.get("$text") if isinstance(channel, dict) else channel) or "Json"
                    message = str(obj.get("message") or "")
                    if category != "Json" and message.startswith(f"{category}: "):
                        message = message[len(category) + 2:]
                    yield number, str(category), verbosity, message, source
                    continue
            match = TEXT_LINE.match(line)
            if match:
                yield number, match.group("category"), match.group("verbosity") or "Log", match.group("message"), None
            else:
                yield number, "", "Log", line, None


def digest(path: Path) -> dict:
    problems: dict[tuple, dict] = {}
    per_category = collections.Counter()
    markers = []
    for number, category, verbosity, message, source in records(path):
        if category:
            per_category[category] += 1
        marker = UE_RUN.search(message)
        if marker:
            markers.append((number, marker.group(0)))
        if verbosity not in ("Fatal", "Error", "Warning") or message.startswith("[Callstack]") or not message.strip():
            continue  # callstack frames and blank error lines belong to the error before them
        level = "error" if verbosity in ("Fatal", "Error") else "warning"
        key = (level, category, fold(message))
        entry = problems.setdefault(key, {"level": level, "category": category, "message": message.strip()[:300],
                                          "first_line": number, "count": 0, "source": source})
        entry["count"] += 1
    return {"log": str(path), "problems": problems, "per_category": per_category, "markers": markers}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("log", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--top", type=int, default=20)
    parser.add_argument("--json", action="store_true", help="print the digest as one JSON object")
    args = parser.parse_args()
    if not args.log.is_file():
        print(f"no such log: {args.log}", file=sys.stderr)
        return 2
    result = digest(args.log)
    problems = result["problems"]
    if args.baseline:
        if not args.baseline.is_file():
            print(f"no such baseline: {args.baseline}", file=sys.stderr)
            return 2
        known = set(digest(args.baseline)["problems"])
        problems = {key: value for key, value in problems.items() if key not in known}
    errors = sorted((v for v in problems.values() if v["level"] == "error"), key=lambda v: (v["first_line"]))
    warnings = sorted((v for v in problems.values() if v["level"] == "warning"), key=lambda v: (-v["count"], v["first_line"]))
    if args.json:
        print(json.dumps({"log": result["log"], "new_only": bool(args.baseline), "errors": errors, "warnings": warnings,
                          "flood": result["per_category"].most_common(args.top), "markers": result["markers"]}, indent=1))
        return 1 if errors else 0
    print(f"{result['log']}: {sum(v['count'] for v in errors)} error line(s) in {len(errors)} distinct, "
          f"{sum(v['count'] for v in warnings)} warning line(s) in {len(warnings)} distinct"
          + (" (new against the baseline)" if args.baseline else ""))
    for title, items in (("errors (first occurrence order)", errors), ("warnings (most frequent first)", warnings[: args.top])):
        if items:
            print(f"\n{title}:")
        for v in items:
            where = f" [{v['source']}]" if v["source"] else ""
            print(f"  {v['count']:6d}x  line {v['first_line']:7d}  {v['category']}: {v['message']}{where}")
    total = sum(result["per_category"].values()) or 1
    print("\nflood (lines per category):")
    for category, count in result["per_category"].most_common(min(args.top, 10)):
        print(f"  {count:8d}  {100 * count / total:5.1f} %  {category}")
    if result["markers"]:
        print("\nmarkers:")
        for number, text in result["markers"][-args.top:]:
            print(f"  line {number:7d}  {text}")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
