"""Merge the pipelines a -WebGPUPipelineRecord run logged into a project's pipeline prewarm lists.

Usage: python -I pipeline_list.py --out <Project>/Build/Wasm/PipelinePrewarm <console.log> [<console.log> ...] [--replace]

A run with -WebGPUPipelineRecord logs every new render and compute pipeline as
"UE_PIPELINE <shader format> <json line>" (WasmPage WasmPipelinePrewarm.cpp); run_page.py writes the page's console to
<out>/console.log. This tool collects those lines into PipelinePrewarm-<shader format>.jsonl, one file per renderer tier,
which UAT stages into the project's Content folder and the game compiles at the end of engine init.

Lines are merged with the list already there (--replace starts it afresh) and deduplicated by the RHI's pipeline key, so
several recording runs (the front end, each map, both tiers) add up. The order is first seen first: the pipelines needed
earliest are compiled first.
"""
import argparse
import json
import os
import re
import sys

MARKER = re.compile(r"UE_PIPELINE (SF_[A-Z0-9_]+) (\{.*\})\s*$")


def identity(line):
    """The RHI's key, per kind: a render and a compute pipeline may share a key value"""
    return ("compute" if "cs" in line else "render", line.get("key"))


def read_list(path):
    entries = []
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for text in f:
                text = text.strip()
                if text:
                    entries.append(json.loads(text))
    return entries


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("logs", nargs="+", help="console logs of -WebGPUPipelineRecord runs")
    parser.add_argument("--out", required=True, help="the project's Build/Wasm/PipelinePrewarm folder")
    parser.add_argument("--replace", action="store_true", help="drop the existing lists instead of merging into them")
    args = parser.parse_args(argv)

    recorded = {}   # shader format -> list of lines, in order
    for log in args.logs:
        with open(log, encoding="utf-8", errors="replace") as f:
            for text in f:
                match = MARKER.search(text)
                if not match:
                    continue
                try:
                    line = json.loads(match.group(2))
                except json.JSONDecodeError:
                    print(f"warning: {log}: an unreadable UE_PIPELINE line skipped", file=sys.stderr)
                    continue
                line.pop("t", None)   # the time it was first made: differs per run, not part of the pipeline
                recorded.setdefault(match.group(1), []).append(line)
    if not recorded:
        print("no UE_PIPELINE lines found: was the run made with -WebGPUPipelineRecord?", file=sys.stderr)
        return 1

    os.makedirs(args.out, exist_ok=True)
    for shader_format, lines in sorted(recorded.items()):
        path = os.path.join(args.out, f"PipelinePrewarm-{shader_format}.jsonl")
        merged = [] if args.replace else read_list(path)
        seen = {identity(line) for line in merged}
        before = len(merged)
        for line in lines:
            if identity(line) not in seen:
                seen.add(identity(line))
                merged.append(line)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            for line in merged:
                f.write(json.dumps(line, separators=(",", ":")) + "\n")
        render = sum(1 for line in merged if "cs" not in line)
        print(f"{path}: {len(merged)} pipelines ({render} render, {len(merged) - render} compute), {len(merged) - before} new")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
