"""Merge the pipelines a -WebGPUPipelineRecord run logged into a project's pipeline prewarm lists.

Usage: python -I pipeline_list.py --out <Project>/Build/Wasm/PipelinePrewarm <console.log> [<console.log> ...] [--replace]

A run with -WebGPUPipelineRecord logs every new render and compute pipeline as
"UE_PIPELINE <shader format> <json line>" (WasmPage WasmPipelinePrewarm.cpp); run_page.py writes the page's console to
<out>/console.log. This tool collects those lines into PipelinePrewarm-<shader format>.jsonl, one file per renderer tier,
which UAT stages into the project's Content folder and the game compiles at the end of engine init.

Lines are merged with the list already there (--replace starts it afresh) and deduplicated by the RHI's pipeline key, so
several recording runs (the front end, each map, both tiers) add up. The order is first seen first: the pipelines needed
earliest are compiled first. Console logs may be gzipped (.gz), as the harness keeps them.

Split at ready: a pipeline a run first made after its "UE_RUN READY" line goes after a {"after":"ready"} line, which
the game's prewarm queues at its ready signal instead of at the end of engine init (Wasm.PipelinePrewarmSplit), so the
start-up part does not wait behind pipelines nobody draws before the game is ready. A pipeline any run made before its
ready line stays in the start-up part. --no-split writes one part, as before.

The RHI also logs a timing line per async pipeline under the same marker ({"compiled": <key>, "ms": ...}). Those are not
pipelines: they are left out, and dropped from an existing list too (the game's prewarm counts them as unusable lines).
"""
import argparse
import gzip
import json
import os
import re
import sys

MARKER = re.compile(r"UE_PIPELINE (SF_[A-Z0-9_]+) (\{.*\})\s*$")
READY = re.compile(r"\bUE_RUN READY\b")
AFTER_READY = {"after": "ready"}


def identity(line):
    """The RHI's key, per kind: a render and a compute pipeline may share a key value"""
    return ("compute" if "cs" in line else "render", line.get("key"))


def is_pipeline(line):
    """A pipeline line has the RHI's key and its shaders; a timing line ({"compiled": <key>, "ms": ...}) has neither"""
    return "key" in line and ("vs" in line or "cs" in line)


def read_list(path):
    """The list's pipelines and, for each, whether it is in the after-ready part"""
    entries = []
    after = False
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for text in f:
                text = text.strip()
                if text:
                    line = json.loads(text)
                    if line == AFTER_READY:
                        after = True
                    elif is_pipeline(line):
                        entries.append((line, after))
    return entries


def open_log(path):
    if path.endswith(".gz"):
        return gzip.open(path, "rt", encoding="utf-8", errors="replace")
    return open(path, encoding="utf-8", errors="replace")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("logs", nargs="+", help="console logs of -WebGPUPipelineRecord runs")
    parser.add_argument("--out", required=True, help="the project's Build/Wasm/PipelinePrewarm folder")
    parser.add_argument("--replace", action="store_true", help="drop the existing lists instead of merging into them")
    parser.add_argument("--no-split", action="store_true", help="one part: the game queues every pipeline at engine init")
    args = parser.parse_args(argv)

    recorded = {}   # shader format -> list of (line, made after the run's ready line), in order
    timing = 0
    for log in args.logs:
        ready = False
        with open_log(log) as f:
            for text in f:
                if READY.search(text):
                    ready = True
                match = MARKER.search(text)
                if not match:
                    continue
                try:
                    line = json.loads(match.group(2))
                except json.JSONDecodeError:
                    print(f"warning: {log}: an unreadable UE_PIPELINE line skipped", file=sys.stderr)
                    continue
                if not is_pipeline(line):
                    timing += 1
                    continue
                line.pop("t", None)   # the time it was first made: differs per run, not part of the pipeline
                recorded.setdefault(match.group(1), []).append((line, ready and not args.no_split))
    if not recorded:
        print("no UE_PIPELINE lines found: was the run made with -WebGPUPipelineRecord?", file=sys.stderr)
        return 1

    os.makedirs(args.out, exist_ok=True)
    for shader_format, lines in sorted(recorded.items()):
        path = os.path.join(args.out, f"PipelinePrewarm-{shader_format}.jsonl")
        merged = {}   # identity -> [line, after ready], in first-seen order
        for line, after in ([] if args.replace else read_list(path)) + lines:
            key = identity(line)
            if key not in merged:
                merged[key] = [line, after and not args.no_split]
            elif not after:
                merged[key][1] = False   # a run made it before its ready line: it is a start-up pipeline
        before = 0 if args.replace else len(read_list(path))
        start_up = [line for line, after in merged.values() if not after]
        after_ready = [line for line, after in merged.values() if after]
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            for line in start_up:
                f.write(json.dumps(line, separators=(",", ":")) + "\n")
            if after_ready:
                f.write(json.dumps(AFTER_READY, separators=(",", ":")) + "\n")
                for line in after_ready:
                    f.write(json.dumps(line, separators=(",", ":")) + "\n")
        render = sum(1 for line, _ in merged.values() if "cs" not in line)
        print(f"{path}: {len(merged)} pipelines ({render} render, {len(merged) - render} compute; {len(start_up)} start-up, "
              f"{len(after_ready)} after ready), {len(merged) - before} new")
    if timing:
        print(f"{timing} timing lines left out (not pipelines)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
