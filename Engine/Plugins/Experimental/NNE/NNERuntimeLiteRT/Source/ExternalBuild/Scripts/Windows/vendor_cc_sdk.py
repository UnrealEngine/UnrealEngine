# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Vendor the LiteRT C++ SDK (litert_cc_sdk.zip) into the two consumer modules.

The zip's litert/ subtree is split, by a fixed partition rule, across:
  NNELiteRTCxx/litert/       -- the .cc consumer-link sources + cc/ wrappers + core/
  NNELiteRT/Internal/litert/ -- the c/ C-API headers + build_common/ (dispatch headers)

Both modes build a fully-validated candidate tree in a temp dir first (so no failure
path ever leaves the real trees half-written). --verify then diffs the candidate
against the committed trees (EOL-insensitive) and changes nothing; default mode
promotes the candidate into the real trees and reports stale files for `p4 delete`.

Input trust: the zip is SHA-pinned in VersionManifest.txt and verified by
VendorCcSdk.bat before this runs; the patches are P4-committed. The defenses here
(safe extraction, allowlists, patch-scope checks, staged writes) are robustness
guards against an upstream layout surprise or a partial run -- not an untrusted-
upload boundary.

Run via VendorCcSdk.bat.
"""

import argparse
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

# --- Partition rule (derived + verified against the committed v2.1.5 tree) -----
#   litert/c/**/*.cc        -> NNELiteRTCxx        (sources that compile)
#   litert/c/**/*.h         -> NNELiteRT/Internal  (C-API / dispatch headers)
#   litert/cc/**            -> NNELiteRTCxx        (C++ wrappers)
#   litert/core/**          -> NNELiteRTCxx
#   litert/build_common/**  -> NNELiteRT/Internal  (only build_config.h.in is here)
#   litert/tools/**         -> pruned (standalone tool mains; never vendored)
KNOWN_TOPS = {"c", "cc", "core", "build_common", "tools"}
PRUNED_TOPS = {"tools"}

# Only these extensions are vendored; anything else under a known tree is an
# unexpected upstream file we refuse to copy blind (fail loudly for review).
ALLOWED_EXTS = {".cc", ".h", ".inc", ".in"}

# build_config.h is the hand-configured output of the vendored build_config.h.in
# (GPU/NPU both enabled for the UE build); NOT in the zip -- never write it.
GENERATED_KEEP = "litert/build_common/build_config.h"

ZIP_TOP = "litert_cc_sdk"  # the single top-level dir inside the release zip


def route(rel: str):
    """Map a zip path 'litert/<top>/...' to 'cxx', 'internal', None (pruned), or
    '?' (uncovered -- a new upstream dir the rule does not handle)."""
    parts = rel.split("/")
    if len(parts) < 2 or parts[1] not in KNOWN_TOPS:
        return "?"
    top = parts[1]
    if top in PRUNED_TOPS:
        return None
    if top == "c":
        return "cxx" if rel.endswith(".cc") else "internal"
    if top in ("cc", "core"):
        return "cxx"
    return "internal"  # build_common


def norm(path: Path) -> bytes:
    """File bytes with CRLF->LF (committed tree is CRLF, the zip extract LF; P4
    stores text as LF). Byte compare -- no lossy decode."""
    return path.read_bytes().replace(b"\r\n", b"\n")


def die_list(msg: str, items: list):
    """Print a labeled list of items to stdout then exit with code 1."""
    print(f"[X] {msg}:")
    for it in items:
        print(f"      {it}")
    sys.exit(1)


def safe_extract(zip_path: Path, dest: Path) -> Path:
    """Member-by-member extract with path-containment + no-symlink checks (never
    a raw extractall on a supply-chain archive). Returns the <ZIP_TOP> root."""
    dest = dest.resolve()
    with zipfile.ZipFile(zip_path) as z:
        for info in z.infolist():
            name = info.filename
            if name.endswith("/"):
                continue
            if stat.S_ISLNK(info.external_attr >> 16):
                sys.exit(f"[X] zip has a symlink entry: {name}")
            if Path(name).is_absolute() or ".." in name.replace("\\", "/").split("/"):
                sys.exit(f"[X] unsafe zip entry path: {name}")
            target = (dest / name).resolve()
            if dest != target and dest not in target.parents:
                sys.exit(f"[X] zip entry escapes dest: {name}")
            target.parent.mkdir(parents=True, exist_ok=True)
            with z.open(info) as s, open(target, "wb") as d:
                shutil.copyfileobj(s, d)
    root = dest / ZIP_TOP
    if not (root / "litert").is_dir():
        sys.exit(f"[X] {zip_path.name} has no {ZIP_TOP}/litert/ tree")
    return root


def patch_targets(patch: Path) -> list:
    """The b/-side paths a patch touches (parsing '+++ ' lines; -p1 convention)."""
    targets = []
    for line in patch.read_text(errors="replace").splitlines():
        if line.startswith("+++ "):
            p = line[4:].split("\t")[0].strip()
            if p != "/dev/null":
                targets.append(p[2:] if p.startswith("b/") else p)
    return targets


def apply_patches(patch_dir: Path, roots: dict):
    """Apply every VendoredHeaders/*.patch, after asserting it touches only
    litert/** files that route to a single tree (no out-of-tree writes)."""
    for patch in sorted(patch_dir.glob("*.patch")):
        targets = patch_targets(patch)
        if not targets:
            sys.exit(f"[X] patch touches no files (unreadable?): {patch.name}")
        keys = set()
        for t in targets:
            if not t.startswith("litert/") or ".." in t.split("/"):
                sys.exit(f"[X] patch {patch.name} touches '{t}' outside litert/")
            k = route(t)
            if k in (None, "?"):
                sys.exit(f"[X] patch {patch.name} target '{t}' is not a vendored file")
            keys.add(k)
        if len(keys) != 1:
            sys.exit(f"[X] patch {patch.name} spans trees {keys}; split it per tree")
        root = roots[keys.pop()]
        # The candidate tree is LF (zip bytes as-is) but P4 materializes the
        # committed patch with client line endings (CRLF on Windows); git apply
        # matches context bytes exactly, so normalize the patch to LF first.
        tf = tempfile.NamedTemporaryFile(suffix=".patch", delete=False)
        try:
            with tf:
                tf.write(patch.read_bytes().replace(b"\r\n", b"\n"))
            if subprocess.run(["git", "apply", "-p1", tf.name], cwd=root, check=False).returncode:
                sys.exit(f"[X] git apply failed: {patch.name}")
        finally:
            Path(tf.name).unlink(missing_ok=True)


def build_candidate(src_root: Path, roots: dict, patch_dir: Path):
    """Route the zip's litert/ subtree into roots['cxx']/['internal'], then patch.
    Fails (touching nothing further) on any uncovered dir or unexpected file type."""
    uncovered, unexpected = [], []
    for f in sorted((src_root / "litert").rglob("*")):
        if not f.is_file():
            continue
        rel = f.relative_to(src_root).as_posix()
        key = route(rel)
        if key is None:
            continue
        if key == "?":
            uncovered.append(rel)
            continue
        if f.suffix not in ALLOWED_EXTS:
            unexpected.append(rel)
            continue
        dst = roots[key] / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(f, dst)  # bytes as-is (LF); P4 normalizes text on submit
    if uncovered:
        die_list("zip has files under litert/ not covered by the partition rule "
                 "(new upstream dir -- extend KNOWN_TOPS + route())", uncovered)
    if unexpected:
        die_list(f"zip has unexpected file types under litert/ "
                 f"(allowed: {', '.join(sorted(ALLOWED_EXTS))})", unexpected)
    apply_patches(patch_dir, roots)


def tree_rels(root: Path, skip: set) -> set:
    """Return root-relative posix paths of all files under root/litert/, minus skip."""
    base = root / "litert"
    if not base.is_dir():
        return set()
    return {p.relative_to(root).as_posix() for p in base.rglob("*") if p.is_file()} - skip


def validate_manifests(src_root: Path, cmakelists: Path):
    """Cross-check the zip's own srcs manifest against the CMakeLists compile list.
    A WARNING, not fatal: NNELITERTCXX_SOURCES is a curated subset by design."""
    srcs_txt = src_root / "litert_cc_sdk_srcs.txt"
    if not srcs_txt.is_file():
        print("[warn] zip has no litert_cc_sdk_srcs.txt; skipping compile-list check")
        return
    zip_srcs = {line.strip() for line in srcs_txt.read_text().splitlines() if line.strip()}
    cmake_srcs = {line.replace("../", "").strip()
                  for line in cmakelists.read_text().splitlines()
                  if line.strip().startswith("../litert/") and line.strip().endswith(".cc")}
    missing, extra = zip_srcs - cmake_srcs, cmake_srcs - zip_srcs
    for s in sorted(missing):
        print(f"[warn] SDK ships {s} but NNELITERTCXX_SOURCES omits it -- review")
    for s in sorted(extra):
        print(f"[warn] {cmakelists.name} compiles {s} not in the SDK srcs manifest")
    if not missing and not extra:
        print(f"[ok] compile list matches the SDK srcs manifest ({len(zip_srcs)} sources)")


def diff(committed: Path, candidate: Path, skip: set) -> list:
    """Compare two litert/ trees; return human-readable difference strings."""
    cset, kset = tree_rels(committed, skip), tree_rels(candidate, skip)
    out = [f"  only in committed tree: {r}" for r in sorted(cset - kset)]
    out += [f"  only in re-vendored zip: {r}" for r in sorted(kset - cset)]
    out += [f"  content differs: {r}" for r in sorted(cset & kset)
            if norm(committed / r) != norm(candidate / r)]
    return out


def main():
    """Parse arguments and run the vendor or verify pass."""
    ap = argparse.ArgumentParser(description="Vendor the LiteRT C++ SDK zip.")
    ap.add_argument("--zip", required=True, type=Path)
    ap.add_argument("--cxx", required=True, type=Path, help="NNELiteRTCxx module root")
    ap.add_argument("--internal", required=True, type=Path, help="NNELiteRT/Internal root")
    ap.add_argument("--patch-dir", required=True, type=Path)
    ap.add_argument("--cmakelists", type=Path, help="<version>/CMakeLists.txt to cross-check")
    ap.add_argument("--verify", action="store_true",
                    help="diff a temp re-vendor against the committed trees; touch nothing")
    args = ap.parse_args()

    if not args.zip.is_file():
        sys.exit(f"[X] --zip not a file: {args.zip}")
    if not args.patch_dir.is_dir():
        sys.exit(f"[X] --patch-dir not a dir: {args.patch_dir}")
    for r in (args.cxx, args.internal):
        if not r.is_dir():
            sys.exit(f"[X] not a dir: {r}")
    if args.cmakelists is not None and not args.cmakelists.is_file():
        sys.exit(f"[X] --cmakelists not found: {args.cmakelists}")

    with tempfile.TemporaryDirectory(prefix="nnelitertcxx-vendor-") as tmp:
        tmp = Path(tmp)
        src_root = safe_extract(args.zip, tmp / "extract")
        if args.cmakelists is not None:
            validate_manifests(src_root, args.cmakelists)

        # Always build + validate the candidate in temp first; the real trees are
        # only ever touched below, after every check has passed.
        cand = {"cxx": tmp / "candidate" / "cxx", "internal": tmp / "candidate" / "internal"}
        build_candidate(src_root, cand, args.patch_dir)
        keep = tree_rels(cand["cxx"], set()) | tree_rels(cand["internal"], set()) | {GENERATED_KEEP}
        print(f"[ok] candidate built + patched ({len(keep) - 1} files)")

        if args.verify:
            problems = diff(args.cxx, cand["cxx"], {GENERATED_KEEP})
            problems += diff(args.internal, cand["internal"], {GENERATED_KEEP})
            if problems:
                print("[X] committed tree does NOT match the pinned zip + patch:")
                print("\n".join(problems))
                sys.exit(1)
            print(f"[ok] committed tree matches the pinned zip + patch (+ kept {GENERATED_KEEP})")
            return

        # Promote the validated candidate into the real roots, then report stale.
        reals = {"cxx": args.cxx, "internal": args.internal}
        for key, real in reals.items():
            for rel in tree_rels(cand[key], set()):
                dst = real / rel
                if dst.is_symlink():
                    sys.exit(f"[X] destination is a symlink, refusing to write: {dst}")
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(cand[key] / rel, dst)
        for real in reals.values():
            for rel in sorted(tree_rels(real, keep)):
                print(f"[stale] {real.name}/{rel} no longer in the SDK -- p4 delete it")


if __name__ == "__main__":
    main()
