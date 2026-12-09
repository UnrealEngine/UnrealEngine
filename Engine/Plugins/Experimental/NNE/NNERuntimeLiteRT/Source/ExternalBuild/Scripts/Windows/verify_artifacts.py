# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Verify the one-click build produced its deliverables for a platform.

Asserts -- against the FINAL homes, not a hand-list -- that the runtime DLL/.so
exists and matches its SHA pin, every consumer static lib exists and is non-empty,
and abseil's produced header carries the pinned inline-namespace tag. The volatile
set (the ~90 absl_* libs) is read from NNELiteRTAbseil.Build.cs Libs[] so it tracks
the build; the fixed LiteRT/Cxx deliverables come from their known homes.

This is the BUILD test (did the build PRODUCE the artifacts), distinct from the
VENDOR test (VendorCcSdk.bat -verify: are the SOURCE inputs correct) and the INSTALL
test (did the artifacts reach their staged homes).

Output is a per-category summary by default (--verbose lists every file). Run via
VerifyArtifacts.bat. Win64 + Android only -- console homes are NDA-tree and self-
covered by their extension builds (the base stays platform-agnostic).
"""

import argparse
import hashlib
import re
import sys
from pathlib import Path
from typing import NoReturn

# Per-platform shape: the lib-dir leaf, the static-lib filename templates, the
# runtime binary, and whether an import lib is produced (Win64 only).
SHAPE = {
    "Win64":   {"libdir": "Win64",        "absl": "{}.lib",  "cxx": "NNELiteRTCxx.lib",
                "runtime": ("Win64", "libLiteRt.dll"),            "import": True},
    "Android": {"libdir": "Android/ARM64", "absl": "lib{}.a", "cxx": "libNNELiteRTCxx.a",
                "runtime": ("Android/arm64-v8a", "libLiteRt.so"), "import": False},
}


def fail(msg: str) -> NoReturn:
    """Print an error to stderr and exit with code 1 (never returns)."""
    print(f"[X] {msg}", file=sys.stderr)
    sys.exit(1)


def read_required_text(path: Path) -> str:
    """Read a required UTF-8 text file; fail() naming the path on any OS error."""
    try:
        return path.read_text(encoding="utf-8")
    except OSError as e:
        fail(f"failed to read {path}: {e}")


def normalize_sha256(value: str, label: str) -> str:
    """Lower-case and validate a 64-hex-char SHA-256 string; fail() if malformed."""
    value = value.strip().lower()
    if not re.fullmatch(r"[0-9a-f]{64}", value):
        fail(f"{label} is not a valid SHA-256: {value!r}")
    return value


def parse_absl_libs(build_cs: Path) -> list[str]:
    """Return the absl_* lib names declared in the Libs[] initializer of a Build.cs."""
    # Pull absl_* names from the Libs[] initializer specifically -- a stray absl_*
    # in a comment or diagnostic string can't pad the set, and an empty or renamed
    # array fails closed instead of silently reporting 0/0 as a pass. The init is
    # "Libs = new[] { ... };" (also accepts "new string[]" or a bare "{").
    text = read_required_text(build_cs)
    m = re.search(r"\bLibs\b\s*=\s*(?:new\s*(?:string\s*)?\[\]\s*)?\{(.*?)\}\s*;", text, re.S)
    if not m:
        fail(f"could not find Libs[] initializer in {build_cs}")
    libs = list(dict.fromkeys(re.findall(r'"(absl_[a-z0-9_]+)"', m.group(1))))
    if not libs:
        fail(f"Libs[] in {build_cs} contains no absl_* entries")
    return libs


def options_header_has_namespace(path: Path, namespace: str) -> bool:
    """True if abseil's options.h #defines ABSL_OPTION_INLINE_NAMESPACE_NAME as namespace."""
    pattern = (r"(?m)^\s*#\s*define\s+ABSL_OPTION_INLINE_NAMESPACE_NAME\s+"
               + re.escape(namespace) + r"(?:\s|$)")
    return re.search(pattern, read_required_text(path)) is not None


def sha256(path: Path) -> str:
    """Return the streaming SHA-256 hex digest of a file (1 MiB blocks)."""
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def file_ok(path: Path) -> bool:
    """True if path is an existing, non-empty file; I/O errors count as absent."""
    try:
        return path.is_file() and path.stat().st_size > 0
    except OSError:
        return False


def main():
    """Parse arguments and verify every declared deliverable for the platform."""
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--plugin-root", required=True, type=Path)
    ap.add_argument("--platform", required=True, choices=sorted(SHAPE))
    ap.add_argument("--absl-version", required=True)
    ap.add_argument("--litert-version", required=True)
    ap.add_argument("--absl-namespace", required=True)
    ap.add_argument("--runtime-sha", required=True)
    ap.add_argument("--verbose", action="store_true", help="list every checked file")
    args = ap.parse_args()

    runtime_sha = normalize_sha256(args.runtime_sha, "--runtime-sha")

    s = SHAPE[args.platform]
    tp = args.plugin_root / "Source" / "ThirdParty"
    binroot = args.plugin_root / "Binaries" / "ThirdParty" / "NNELiteRT"

    # Each group: (name, note, oks[list of labels], fails[list of "label (why)"]).
    groups = []

    # 1. abseil libs -- the one volatile set, read from Build.cs Libs[].
    libs = parse_absl_libs(tp / "NNELiteRTAbseil" / "NNELiteRTAbseil.Build.cs")
    absl_dir = tp / "NNELiteRTAbseil" / args.absl_version / "lib" / s["libdir"] / "Release"
    oks, fails = [], []
    for name in libs:
        fn = s["absl"].format(name)
        (oks if file_ok(absl_dir / fn) else fails).append(fn)
    groups.append(("abseil libs", str(absl_dir), oks, fails))

    # 2. abseil produced header carries the pinned inline-namespace tag.
    options_h = (tp / "NNELiteRTAbseil" / args.absl_version
                 / "include" / "absl" / "base" / "options.h")
    if not file_ok(options_h):
        groups.append(("abseil header+tag", "", [], ["options.h (missing or empty)"]))
    elif not options_header_has_namespace(options_h, args.absl_namespace):
        groups.append(("abseil header+tag", "", [], [f"options.h (tag != {args.absl_namespace})"]))
    else:
        groups.append(("abseil header+tag", "", [f"options.h carries {args.absl_namespace}"], []))

    # 3. NNELiteRTCxx consumer lib.
    cxx = tp / "NNELiteRTCxx" / args.litert_version / "lib" / s["libdir"] / "Release" / s["cxx"]
    cxx_ok = file_ok(cxx)
    groups.append(("NNELiteRTCxx lib", "",
                   [s["cxx"]] if cxx_ok else [], [] if cxx_ok else [f"{s['cxx']} ({cxx})"]))

    # 4. import lib (Win64 only -- Android links the .so directly).
    if s["import"]:
        imp = tp / "NNELiteRT" / "lib" / "Win64" / "Release" / "libLiteRt.lib"
        imp_ok = file_ok(imp)
        groups.append(("import lib", "",
                       ["libLiteRt.lib"] if imp_ok else [],
                       [] if imp_ok else [f"libLiteRt.lib ({imp})"]))

    # 5. runtime DLL/.so present + matches the manifest SHA pin.
    rsub, rfile = s["runtime"]
    runtime = binroot / rsub / rfile
    if not file_ok(runtime):
        groups.append(("runtime+SHA", "", [], [f"{rfile} (missing: {runtime})"]))
    else:
        # Report an I/O failure (a handle still held by a build step, a
        # dropped share) as a normal fail entry, not a traceback.
        try:
            got = sha256(runtime)
        except OSError as e:
            groups.append(("runtime+SHA", "", [], [f"{rfile} (unreadable: {e})"]))
        else:
            if got == runtime_sha:
                groups.append(("runtime+SHA", "", [f"{rfile}  sha {got[:12]}..ok"], []))
            else:
                groups.append(("runtime+SHA", "", [],
                               [f"{rfile} sha {got[:12]}.. != pin {runtime_sha[:12]}.."]))

    # Render the per-category summary (full file list under --verbose).
    total_ok = total_fail = 0
    for name, note, oks, fails in groups:
        total_ok += len(oks)
        total_fail += len(fails)
        mark = "[X]" if fails else "[ok]"
        count = f"{len(oks)}/{len(oks) + len(fails)}"
        # For a single-item group, surface its one detail (tag value / SHA) inline.
        detail = oks[0] if (not args.verbose and len(oks) == 1 and not fails) else note
        print(f"  {mark} {name:<18}{count:>7}   {detail}".rstrip())
        if args.verbose:
            for o in oks:
                print(f"           + {o}")
        for fobj in fails:
            print(f"           X {fobj}")

    if total_fail:
        print(f"[X] {args.platform}: {total_fail} missing/bad of "
              f"{total_ok + total_fail} declared deliverables")
        sys.exit(1)
    print(f"[ok] {args.platform}: all {total_ok} declared deliverables present")


if __name__ == "__main__":
    main()
