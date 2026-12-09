"""`uewasm stage`: writes a stage's lists, or puts a code-only rebuild into an existing stage.

`lists` writes wasm-manifest.json and then wasm-cache.json from the staged files; UAT runs it after staging.
`update-binaries` copies changed scripts and modules in, removes their stale .br files, and rewrites wasm-cache.json
last so the service worker fetches the new build. Each write replaces a whole file, so a page loading meanwhile sees
the old file or the new one.
"""

from __future__ import annotations

import argparse
import os
import shutil
import sys
from pathlib import Path

from uewasm.lib import contract
from uewasm.lib.manifest import CacheEntry, hash_file, read_cache_list, render_cache_list, write_atomically
from uewasm.lib.stage import binaries_folder
from uewasm.lib.wasm_binary import code_hash
from uewasm.stage.binaries import built_for_stage, file_set_problems, listed_binaries, updated_entry
from uewasm.stage.lists import Listed, cache_entry, classify, mount_entry

EXIT = contract.load().exit_codes
CACHE_LIST: str = contract.load().raw["stage"]["lists"]["cache"]
MOUNT_LIST: str = contract.load().raw["stage"]["lists"]["mounts"]


def add_command(commands: argparse._SubParsersAction[argparse.ArgumentParser]) -> None:  # pyright: ignore[reportPrivateUsage]
    stage = commands.add_parser("stage", help="change an existing stage")
    actions = stage.add_subparsers(dest="action", required=True)
    lists = actions.add_parser("lists", help="write the stage's mount and cache lists from its files")
    lists.add_argument("--stage", required=True, type=Path, help="the staged page folder")
    lists.set_defaults(run=run_lists)
    update = actions.add_parser("update-binaries", help="put a code-only rebuild into a stage")
    update.add_argument("--project", required=True, type=Path, help="the .uproject the stage was made from")
    update.add_argument("--stage", required=True, type=Path, help="the staged page folder")
    update.set_defaults(run=run)


def run_lists(args: argparse.Namespace) -> int:
    stage: Path = args.stage
    if not stage.is_dir():
        return _fail(f"--stage {stage} is not a folder", EXIT["setup"])
    # A stage without its cache list is unfinished, so a writer that stops here leaves no list naming missing bytes.
    for name in (CACHE_LIST, MOUNT_LIST):
        (stage / name).unlink(missing_ok=True)
        (stage / (name + ".br")).unlink(missing_ok=True)
    mounts: list[CacheEntry] = []
    cached: list[CacheEntry] = []
    for path in sorted(p for p in stage.rglob("*") if p.is_file()):
        relative = path.relative_to(stage).as_posix()
        listed = classify(relative)
        if listed is Listed.NOT_LISTED:
            continue
        hashes = hash_file(path)
        code = code_hash(path.read_bytes()) if path.suffix == ".wasm" else None
        cached.append(cache_entry(relative, hashes, code))
        if listed is Listed.MOUNT:
            mounts.append(mount_entry(relative, hashes.size))
    write_atomically(stage / MOUNT_LIST, render_cache_list(mounts))
    write_atomically(stage / CACHE_LIST, render_cache_list(cached))
    print(f"stage: {MOUNT_LIST} mounts {len(mounts)} file(s), {CACHE_LIST} caches {len(cached)}")
    return EXIT["ok"]


def run(args: argparse.Namespace) -> int:
    stage: Path = args.stage
    project: Path = args.project
    cache_path = stage / CACHE_LIST
    if not cache_path.is_file():
        return _fail(f"no {CACHE_LIST} in {stage}: package the stage first", EXIT["setup"])
    try:
        entries = read_cache_list(cache_path)
    except (OSError, ValueError) as error:
        return _fail(str(error), EXIT["setup"])
    folder = binaries_folder(project.stem)
    listed = listed_binaries(entries or [], project.stem)
    if not listed:
        return _fail(f"{CACHE_LIST} lists nothing under {folder}: stage and package once", EXIT["error"])
    # The stage keeps the project's folders under the project's name.
    built_folder = project.parent / Path(folder).relative_to(project.stem)
    built = built_for_stage(os.listdir(built_folder) if built_folder.is_dir() else [], sorted(listed))
    if problems := file_set_problems(built, sorted(listed)):
        for problem in problems:
            print(f"stage: {folder}/{problem}", file=sys.stderr)
        return EXIT["error"]
    fresh: dict[str, CacheEntry] = {}
    for name in built:
        if (entry := _update(built_folder / name, stage / folder / name, listed[name])) is not None:
            fresh[str(entry["url"])] = entry
    if not fresh:
        print("stage: the stage already has this build")
        return EXIT["ok"]
    updated = [fresh.get(str(entry["url"]), entry) for entry in entries or []]
    write_atomically(cache_path, render_cache_list(updated))  # last: the list names only bytes now in place
    cache_path.with_name(CACHE_LIST + ".br").unlink(missing_ok=True)
    print(f"stage: {len(fresh)} file(s) updated in {stage}; reload the page")
    return EXIT["ok"]


def _update(source: Path, target: Path, entry: CacheEntry) -> CacheEntry | None:
    """Copies one binary if it changed; returns its new entry, or None if it did not change."""
    hashes = hash_file(source)
    if hashes.sha256 == entry.get("sha256"):
        print(f"  unchanged {target.name}")
        return None
    temp = target.with_name(target.name + ".tmp")
    shutil.copyfile(source, temp)
    os.replace(temp, target)
    target.with_name(target.name + ".br").unlink(missing_ok=True)
    code = code_hash(source.read_bytes()) if source.suffix == ".wasm" else None
    print(f"  updated   {target.name} ({hashes.size:,} bytes, sha256 {hashes.sha256[:12]})")
    return updated_entry(entry, hashes, code)


def _fail(message: str, code: int) -> int:
    print(f"stage: {message}", file=sys.stderr)
    return code
