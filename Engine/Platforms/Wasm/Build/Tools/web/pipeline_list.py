"""Merge the pipelines a -WebGPUPipelineRecord run logged into a project's pipeline prewarm lists.

Usage: python -I pipeline_list.py --out <Project>/Build/Wasm/PipelinePrewarm <console.log> [<console.log> ...]
                                 [--replace | --prune] [--no-split]

A run with -WebGPUPipelineRecord logs every new render and compute pipeline as
"UE_PIPELINE <shader format> <json line>" (WasmPage WasmPipelinePrewarm.cpp); run_page.py writes the page's console to
<out>/console.log. This tool collects those lines into PipelinePrewarm-<shader format>.jsonl, one file per renderer tier,
which UAT stages into the project's Content folder and the game compiles at the end of engine init.

Lines are merged with the list already there (--replace starts it afresh) and deduplicated by the RHI's pipeline key, so
several recording runs (the front end, each map, both tiers) add up. The order is first seen first: the pipelines needed
earliest are compiled first. Console logs may be gzipped (.gz), as the harness keeps them.

--prune keeps the list's order but drops every pipeline that none of the given logs recorded: re-record the project's runs
after a content change and prune with all of them, so pipelines of deleted or changed materials do not stay in the list
for good. It prunes only the tiers the logs recorded (another tier's list is left as it is, with a note), and it changes
nothing when a log holds an unreadable UE_PIPELINE line, since that pipeline would look unrecorded. A list line that
cannot be read (cut off, or not UTF-8) is skipped with a warning, and the list is written to a temporary file that
replaces it only when complete, so an interrupted run never leaves a cut-off list behind.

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
import shutil
import sys

MARKER = re.compile(r"UE_PIPELINE (SF_[A-Z0-9_]+) (\{.*\})\s*$")
RECORD = re.compile(r"\bUE_PIPELINE\b")   # any part of a record, also one cut off anywhere after the marker
READY = re.compile(r"\bUE_RUN READY\b")
AFTER_READY = {"after": "ready"}
REPLACED = "\ufffd"   # what a byte that is not UTF-8 decodes to: a line holding one is treated as unreadable


def identity(line):
    """The RHI's key, per kind: a render and a compute pipeline may share a key value"""
    return ("compute" if "cs" in line else "render", line.get("key"))


def is_pipeline(line):
    """A pipeline line has the RHI's key and its shaders; a timing line ({"compiled": <key>, "ms": ...}) has neither"""
    return "key" in line and ("vs" in line or "cs" in line)


def is_timing(line):
    """The RHI's timing line for an async pipeline: {"compiled": <key>, "ms": ...}, and no pipeline fields"""
    return "compiled" in line and not any(name in line for name in ("key", "vs", "cs"))


def read_list(path):
    """The list's pipelines and, for each, whether it is in the after-ready part. An unreadable line (a list cut off by an
    interrupted run of an older version of this tool, or bytes that are not UTF-8) is skipped with a warning instead of
    stopping the merge, so a damaged pipeline is never written back."""
    entries = []
    after = False
    if os.path.exists(path):
        with open(path, encoding="utf-8", errors="replace") as f:
            for number, text in enumerate(f, 1):
                text = text.strip()
                if text:
                    try:
                        if REPLACED in text:
                            raise ValueError("not UTF-8")
                        line = json.loads(text)
                    except ValueError:   # JSONDecodeError is a ValueError
                        print(f"warning: {path}:{number}: an unreadable line skipped", file=sys.stderr)
                        continue
                    if not isinstance(line, dict):
                        print(f"warning: {path}:{number}: not a pipeline line, skipped", file=sys.stderr)
                        continue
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
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--replace", action="store_true", help="drop the existing lists instead of merging into them")
    modes.add_argument("--prune", action="store_true",
                       help="merge, then drop the pipelines none of the given logs recorded (keeps the list's order)")
    parser.add_argument("--no-split", action="store_true", help="one part: the game queues every pipeline at engine init")
    args = parser.parse_args(argv)

    recorded = {}   # shader format -> list of (line, made after the run's ready line), in order
    timing = 0
    unreadable = 0
    for log in args.logs:
        ready = False
        with open_log(log) as f:
            for text in f:
                if READY.search(text):
                    ready = True
                match = MARKER.search(text)
                if not match:
                    if RECORD.search(text):   # a record cut off after its marker: unreadable, not absent
                        print(f"warning: {log}: an unreadable UE_PIPELINE line skipped", file=sys.stderr)
                        unreadable += 1
                    continue
                try:
                    if REPLACED in match.group(2):
                        raise ValueError("not UTF-8")
                    line = json.loads(match.group(2))
                    if not isinstance(line, dict):
                        raise ValueError("not an object")
                except ValueError:   # JSONDecodeError is a ValueError
                    print(f"warning: {log}: an unreadable UE_PIPELINE line skipped", file=sys.stderr)
                    unreadable += 1
                    continue
                if not is_pipeline(line):
                    if is_timing(line):
                        timing += 1
                    else:   # a record missing its pipeline fields: it may be one of the list's pipelines
                        print(f"warning: {log}: an incomplete UE_PIPELINE record skipped", file=sys.stderr)
                        unreadable += 1
                    continue
                line.pop("t", None)   # the time it was first made: differs per run, not part of the pipeline
                recorded.setdefault(match.group(1), []).append((line, ready and not args.no_split))
    if not recorded:
        print("no UE_PIPELINE lines found: was the run made with -WebGPUPipelineRecord?", file=sys.stderr)
        return 1
    if args.prune and unreadable:
        # a pipeline whose line could not be read would look unrecorded and be pruned: change nothing instead
        print(f"--prune: {unreadable} unreadable UE_PIPELINE line(s) in the logs, so no list was changed; fix or drop "
              "those logs, or merge without --prune", file=sys.stderr)
        return 1

    os.makedirs(args.out, exist_ok=True)
    if args.prune and os.path.isdir(args.out):
        # pruning only applies to the tiers these logs recorded: another tier's list is left as it is, with a note
        for name in sorted(os.listdir(args.out)):
            match = re.fullmatch(r"PipelinePrewarm-(SF_[A-Z0-9_]+)\.jsonl", name)
            if match and match.group(1) not in recorded:
                print(f"{os.path.join(args.out, name)}: not pruned, the logs recorded no {match.group(1)} pipelines")
    for shader_format, lines in sorted(recorded.items()):
        path = os.path.join(args.out, f"PipelinePrewarm-{shader_format}.jsonl")
        existing = [] if args.replace else read_list(path)
        before = {identity(line) for line, _ in existing}
        merged = {}   # identity -> [line, after ready], in first-seen order
        for line, after in existing + lines:
            key = identity(line)
            if key not in merged:
                merged[key] = [line, after and not args.no_split]
            elif not after:
                merged[key][1] = False   # a run made it before its ready line: it is a start-up pipeline
        pruned = 0
        if args.prune:
            # the list's order stays, but only the pipelines these runs made are kept, each in the part these runs put it in
            seen = {}   # identity -> made after ready in every run that made it
            for line, after in lines:
                key = identity(line)
                seen[key] = seen.get(key, True) and after and not args.no_split
            pruned = sum(1 for key in merged if key not in seen)
            merged = {key: [entry[0], seen[key]] for key, entry in merged.items() if key in seen}
        start_up = [line for line, after in merged.values() if not after]
        after_ready = [line for line, after in merged.values() if after]
        # written beside the list and swapped in once complete: an interrupted run (Ctrl+C, a full disk) leaves the old list
        # as it was, never a cut-off one
        temp = path + f".{os.getpid()}.tmp"
        try:
            with open(temp, "w", encoding="utf-8", newline="\n") as f:
                for line in start_up:
                    f.write(json.dumps(line, separators=(",", ":")) + "\n")
                if after_ready:
                    f.write(json.dumps(AFTER_READY, separators=(",", ":")) + "\n")
                    for line in after_ready:
                        f.write(json.dumps(line, separators=(",", ":")) + "\n")
            if os.path.exists(path):
                shutil.copymode(path, temp)   # the replaced list keeps its permissions
            os.replace(temp, path)
        finally:
            if os.path.exists(temp):
                os.remove(temp)
        render = sum(1 for line, _ in merged.values() if "cs" not in line)
        added = sum(1 for key in merged if key not in before)
        print(f"{path}: {len(merged)} pipelines ({render} render, {len(merged) - render} compute; {len(start_up)} start-up, "
              f"{len(after_ready)} after ready), {added} new" + (f", {pruned} pruned" if args.prune else ""))
    if timing:
        print(f"{timing} timing lines left out (not pipelines)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
