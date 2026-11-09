"""Update a staged web build's game module in place after a code-only rebuild, without restaging.

After `Build.bat <Game> Wasm <Config> -Project=...`, copies <Project>/Binaries/Wasm/*.wasm and *.js into the stage, drops
their now-stale .br siblings (serve.py would ignore an older .br anyway; a host would not), and rewrites their size and
sha1 in wasm-cache.json so the page's service worker fetches the new module instead of serving its cached copy.
Everything else in the stage (paks, shaders, page files) is left as it is: use a full stage for content, config or
template changes. Two web tools (this one, prewarm_pack.py install), or a web tool and a stage or package command, on
one stage at once are not supported: each writes the lists it read.

  python -I update_stage_binaries.py --project <ROOT>/Samples/Games/Lyra/Lyra.uproject --stage <STAGE>/Wasm

Only the stage's own configuration is updated: <Game>.js is Development, <Game>-Wasm-<Config>.js any other, and
built files of other configurations are ignored.

Exit 0 when the stage holds the build (updated or already current), 1 when the stage lacks one of the built files of its
configuration (stage and package it once first) or the build lacks one of the stage's, 2 when the stage folder has no
wasm-cache.json (package it first: a stage command removes it).
selftest/update_stage_selftest.py covers it without an engine.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import sys


def sha1_of(path: str) -> str:
    digest = hashlib.sha1()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def config_of(name: str) -> str:
    match = re.search(r"-Wasm-([A-Za-z]+)\.", name)
    return match.group(1) if match else "Development"


def write_cache_list(path: str, entries: list) -> None:
    """Same layout staging writes: one entry per line inside a JSON array."""
    temp = path + ".tmp"
    with open(temp, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("[\n")
        handle.write(",\n".join("  " + json.dumps(entry) for entry in entries))
        handle.write("\n]\n")
    os.replace(temp, path)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--project", required=True, help="the .uproject the stage was made from")
    parser.add_argument("--stage", required=True, help="the staged page folder (holds index.html and wasm-cache.json)")
    parser.add_argument("--force", action="store_true", help="copy even when the sha1 already matches")
    args = parser.parse_args(argv)

    project_dir = os.path.dirname(os.path.abspath(args.project))
    project_name = os.path.splitext(os.path.basename(args.project))[0]
    built = os.path.join(project_dir, "Binaries", "Wasm")
    stage = os.path.abspath(args.stage)
    cache_path = os.path.join(stage, "wasm-cache.json")
    if not os.path.isfile(cache_path):
        print(f"update_stage_binaries: no wasm-cache.json in {stage}: package it first (a stage command, or a package or "
              "prewarm_pack.py install that stopped part way, removes it), then run this again", file=sys.stderr)
        return 2
    with open(cache_path, encoding="utf-8") as handle:
        entries = json.load(handle)
    by_url = {entry.get("url"): entry for entry in entries}

    relative_dir = f"{project_name}/Binaries/Wasm"
    listed = [url.rsplit("/", 1)[1] for url in by_url
              if isinstance(url, str) and url.startswith(relative_dir + "/") and url.endswith((".wasm", ".js"))]
    if not listed:
        print(f"update_stage_binaries: the stage's wasm-cache.json lists nothing under {relative_dir} "
              "(stage and package it once)",
              file=sys.stderr)
        return 1
    # Binaries/Wasm can also hold other configurations' builds; only the stage's own configuration is updated
    configs = {config_of(name) for name in listed}
    names = sorted(name for name in os.listdir(built) if name.endswith((".wasm", ".js")) and config_of(name) in configs)
    # Check every built file before touching the stage, so a refusal never leaves new bytes under old sha1s
    missing = [f"{relative_dir}/{name}" for name in names if f"{relative_dir}/{name}" not in by_url]
    absent = [f"{relative_dir}/{name}" for name in sorted(listed) if name not in names]
    if missing or absent:
        for url in missing:
            print(f"update_stage_binaries: {url} is not in the stage's wasm-cache.json (stage and package it once)",
                  file=sys.stderr)
        for url in absent:
            print(f"update_stage_binaries: {url} is in the stage but was not built (build the stage's configuration)",
                  file=sys.stderr)
        return 1
    changed = 0
    for name in names:
        url = f"{relative_dir}/{name}"
        entry = by_url[url]
        source = os.path.join(built, name)
        target = os.path.join(stage, *url.split("/"))
        digest = sha1_of(source)
        if digest == entry.get("sha1") and not args.force:
            print(f"  unchanged {url}")
            continue
        shutil.copyfile(source, target)
        brotli = target + ".br"
        if os.path.exists(brotli):
            os.remove(brotli)
        entry["size"] = os.path.getsize(target)
        entry["sha1"] = digest
        entry.pop("br", None)   # the page shows progress against size when there is no compressed copy
        changed += 1
        print(f"  updated   {url} ({entry['size']:,} bytes, sha1 {digest[:12]})")

    if changed:
        write_cache_list(cache_path, entries)
        for stale in (cache_path + ".br",):
            if os.path.exists(stale):
                os.remove(stale)
        print(f"update_stage_binaries: {changed} file(s) updated in {stage}; reload the page (no restage needed)")
    else:
        print("update_stage_binaries: the stage already has this build")
    return 0


if __name__ == "__main__":
    sys.exit(main())
