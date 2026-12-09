# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Generate the Qualcomm staged SoC table header, or verify it is still in sync.

The single source is litert/vendors/qualcomm/core/schema/soc_table.cc in the pinned LiteRT clone.
The LiteRT Qualcomm compiler plugin consults only its kSocInfos array -- by model name on the host
and by the device's numeric SoC id on the device, where HtpBackend::Init falls back to the
UNKNOWN_SDM / DspArch::NONE sentinel and fails for any id the array does not list -- so kSocInfos is
the authority for both AOT and JIT. --out (a FQualcommSoc table owned by the Qualcomm vendor file)
therefore carries exactly the kSocInfos entries whose Hexagon architecture is staged under --binaries
(an architecture is staged only when both libQnnHtpV<N>Skel.so and libQnnHtpV<N>Stub.so exist); every
other entry is dropped, because a compile for it could never run.

--verify changes nothing and fails on: the header's staged-architecture list != the architectures on
disk, or a header row on an unstaged architecture; with --litert-tag/--litert-commit, the header's
LiteRT pin != the manifest pin; the set of libraries the UPL copies from the Qualcomm binaries folder
!= the .so files in that folder (either direction), or a shim or skel copied anywhere but the asset
folder, or a stub copied anywhere but libs/; with --source-clone, the header re-rendered from the
clone != the committed header (EOL-insensitive).

Run via GenerateQualcommSocTable.bat.
"""

import argparse
import re
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import NoReturn

SOC_TABLE_REL = Path("litert/vendors/qualcomm/core/schema/soc_table.cc")
STAGED_REL = "Binaries/ThirdParty/NNELiteRTNpuQualcomm/Android/arm64-v8a"
SKEL_RE = re.compile(r"^libQnnHtpV(\d+)Skel\.so$")
STUB_RE = re.compile(r"^libQnnHtpV(\d+)Stub\.so$")
SOC_INFO_RE = re.compile(r'SocInfo\("([^"]+)",\s*SnapdragonModel::[A-Z0-9_]+,\s*DspArch::V(\d+)')
HEADER_PIN_RE = re.compile(r"at LiteRT (\S+) (\S+),")
HEADER_ARCHS_RE = re.compile(r"arm64-v8a: ([0-9 ]+)\.")
HEADER_ROW_RE = re.compile(r'\{ TEXT\("([^"]+)"\), (\d+) \},')
ASSET_DIR = "assets/NNERuntimeLiteRT/Npu/Qualcomm/"
SHIMS = ("libLiteRtDispatch_Qualcomm.so", "libLiteRtCompilerPlugin_Qualcomm.so")
VENDOR_BINARIES_MARKER = "Binaries/ThirdParty/NNELiteRTNpuQualcomm/Android/"
GENERATOR = "Source/ExternalBuild/Scripts/Windows/generate_qualcomm_soc_table.py"


def norm(text: str) -> str:
    """CRLF -> LF so a header file compares equal to the rendered (LF) text."""
    return text.replace("\r\n", "\n")


def die_list(msg: str, items: list[str]) -> NoReturn:
    """Print a labeled list then exit 1."""
    print(f"[X] {msg}:")
    for it in items:
        print(f"      {it}")
    sys.exit(1)


def read_soc_table(clone: Path) -> dict[str, int]:
    """Parse the compiler's kSocInfos out of the pinned clone's soc_table.cc into {model: arch}."""
    rel, path = SOC_TABLE_REL.as_posix(), clone / SOC_TABLE_REL
    if not path.is_file():
        sys.exit(f"[X] compiler SoC table not found: {path}")
    text = path.read_text(encoding="utf-8")
    rows: dict[str, int] = {}
    for model, arch in SOC_INFO_RE.findall(text):
        if model != model.strip().upper():
            sys.exit(f"[X] {rel}: non-canonical model name {model!r} (expected trimmed upper-case)")
        if model in rows:
            sys.exit(f"[X] {rel}: duplicate model {model}")
        rows[model] = int(arch)
    matched, raw, sentinel_rows = len(rows), text.count("SocInfo("), text.count("DspArch::NONE")
    if matched + sentinel_rows != raw:
        sys.exit(
            f"[X] {rel}: parsed {matched} SocInfo rows and skipped {sentinel_rows} "
            f"DspArch::NONE rows, but the file has {raw} SocInfo( occurrences"
        )
    if not rows:
        sys.exit(f"[X] {rel}: parsed no kSocInfos entries")
    return rows


def scan_staged_payload(binaries: Path) -> tuple[set[int], set[str]]:
    """Return the staged architectures (a Skel+Stub pair present) and every .so name in the staged set."""
    if not binaries.is_dir():
        sys.exit(f"[X] --binaries not a dir: {binaries}")
    so_names = {p.name for p in binaries.iterdir() if p.is_file() and p.name.endswith(".so")}
    skels = {int(m.group(1)) for n in so_names if (m := SKEL_RE.match(n))}
    stubs = {int(m.group(1)) for n in so_names if (m := STUB_RE.match(n))}
    return skels & stubs, so_names


def render_header(rows: dict[str, int], staged: set[int], tag: str, commit: str) -> str:
    """Render the generated C++ table, keeping only entries whose architecture is staged, sorted by model."""
    archs = " ".join(str(a) for a in sorted(staged))
    body = [f'\t\t{{ TEXT("{model}"), {arch} }},' for model, arch in sorted(rows.items()) if arch in staged]
    if not body:
        sys.exit("[X] no compiler SoC-table entry maps to a staged Hexagon architecture")
    return "\n".join([
        "// Copyright Epic Games, Inc. All Rights Reserved.",
        f"// GENERATED by {GENERATOR}. Do not edit.",
        f"// Source: {SOC_TABLE_REL.as_posix()} at LiteRT {tag} {commit}, filtered to the Hexagon",
        f"// architectures with a DSP image staged under {STAGED_REL}: {archs}.",
        "#pragma once",
        "",
        "#if WITH_NNE_LITERT_NPU_QUALCOMM",
        "",
        '#include "NNERuntimeLiteRTNpuQualcomm.h"',
        "",
        "namespace UE::NNERuntimeLiteRT::Private::QualcommSocTable",
        "{",
        "\tinline constexpr FQualcommSoc GStagedSocs[] =",
        "\t{",
        *body,
        "\t};",
        "}",
        "",
        "#endif // WITH_NNE_LITERT_NPU_QUALCOMM",
    ]) + "\n"


def parse_header(path: Path) -> tuple[dict[str, int], str, str, list[int]]:
    """Read the committed header; returns (rows, tag, commit, the staged architectures its comment claims)."""
    if not path.is_file():
        sys.exit(f"[X] --out not found: {path}")
    text = norm(path.read_text(encoding="utf-8"))
    pin = HEADER_PIN_RE.search(text)
    if not pin:
        sys.exit(f"[X] {path.name}: no 'at LiteRT <tag> <commit>,' provenance comment")
    archs = HEADER_ARCHS_RE.search(text)
    if not archs:
        sys.exit(f"[X] {path.name}: no 'arm64-v8a: <archs>.' staged-architecture comment")
    rows: dict[str, int] = {}
    for model, arch in HEADER_ROW_RE.findall(text):
        if model != model.strip().upper():
            sys.exit(f"[X] {path.name}: non-canonical model name {model!r}")
        if model in rows:
            sys.exit(f"[X] {path.name}: duplicate model {model}")
        rows[model] = int(arch)
    if not rows:
        sys.exit(f"[X] {path.name}: no '{{ TEXT(\"<model>\"), <arch> }},' rows")
    return rows, pin.group(1), pin.group(2), [int(a) for a in archs.group(1).split()]


def check_upl(upl: Path, so_names: set[str]) -> list[str]:
    """Compare the UPL's Qualcomm copy entries against the binaries folder and return problem strings."""
    if not upl.is_file():
        sys.exit(f"[X] --upl not found: {upl}")
    try:
        root = ET.parse(upl).getroot()
    except ET.ParseError as error:
        sys.exit(f"[X] {upl.name}: not well-formed XML: {error}")
    copies: set[tuple[str, str]] = set()
    for entry in root.iter("copyFile"):
        src = entry.get("src", "").replace("\\", "/")
        if VENDOR_BINARIES_MARKER in src:
            copies.add((Path(src).name, entry.get("dst", "").replace("\\", "/")))
    problems = []
    for name, dst in sorted(copies):
        if (SKEL_RE.match(name) or name in SHIMS) and ASSET_DIR not in dst:
            kind = "skel" if SKEL_RE.match(name) else "shim"
            problems.append(f"{kind} copied outside the asset folder: {name} -> {dst}")
        elif STUB_RE.match(name) and "/libs/" not in dst:
            problems.append(f"stub copied outside libs/: {name} -> {dst}")
    copied = {name for name, _ in copies}
    problems += [
        f"UPL copies a library not on disk: {n} (re-vendor the Qualcomm Android payload, or drop the copyFile)"
        for n in sorted(copied - so_names)
    ]
    problems += [
        f"disk has a library the UPL does not copy: {n} (add a copyFile, or remove the file)"
        for n in sorted(so_names - copied)
    ]
    return problems


def write_staged(path: Path, text: str) -> None:
    """Write via a temp file in the same folder, then replace (never a half-written output)."""
    path.parent.mkdir(parents=True, exist_ok=True)
    tf = tempfile.NamedTemporaryFile(
        "w",
        dir=path.parent,
        suffix=".tmp",
        delete=False,
        newline="\r\n",
        encoding="utf-8",
    )
    try:
        with tf:
            tf.write(text)
    except OSError:
        Path(tf.name).unlink(missing_ok=True)
        raise
    try:
        Path(tf.name).replace(path)
    except OSError as e:
        Path(tf.name).unlink(missing_ok=True)
        sys.exit(f"[X] cannot replace {path}: {e}")


def main():
    """Parse arguments and run the generate or verify pass."""
    ap = argparse.ArgumentParser(description="Generate or verify the Qualcomm staged SoC table header.")
    ap.add_argument("--binaries", required=True, type=Path, help="staged Android set (.../Android/arm64-v8a)")
    ap.add_argument("--upl", required=True, type=Path, help="NNELiteRTNpuQualcomm_UPL.xml")
    ap.add_argument("--out", required=True, type=Path, help="generated header")
    ap.add_argument("--source-clone", type=Path, help="pinned LiteRT clone; carries the compiler SoC table")
    ap.add_argument("--litert-tag", help="tag of the manifest pin (pass together with --litert-commit); "
                    "required to generate, compared to the header in --verify")
    ap.add_argument("--litert-commit", help="commit SHA of the manifest pin (pass together with --litert-tag); "
                    "required to generate, compared to the header in --verify")
    ap.add_argument("--verify", action="store_true", help="change nothing; fail on drift")
    args = ap.parse_args()

    if args.source_clone is not None and not args.source_clone.is_dir():
        sys.exit(f"[X] --source-clone not a dir: {args.source_clone}")
    if bool(args.litert_tag) != bool(args.litert_commit):
        sys.exit("[X] --litert-tag and --litert-commit are one pin; pass both or neither")

    staged, so_names = scan_staged_payload(args.binaries)
    if not staged:
        sys.exit(f"[X] no complete Skel+Stub pair under {args.binaries}")

    if args.verify:
        rows, tag, commit, header_archs = parse_header(args.out)
        problems = []
        if header_archs != sorted(staged):
            problems.append(f"{args.out.name} claims staged architectures {header_archs} but disk has "
                            f"{sorted(staged)}; regenerate with GenerateQualcommSocTable.bat")
        problems += [
            f"{model} is on Hexagon V{arch}, which is not staged"
            for model, arch in sorted(rows.items()) if arch not in staged
        ]
        if args.litert_tag and args.litert_commit and (tag, commit) != (args.litert_tag, args.litert_commit):
            problems.append(f"{args.out.name} is for LiteRT {tag} {commit} but the manifest pins "
                            f"{args.litert_tag} {args.litert_commit}; regenerate with GenerateQualcommSocTable.bat")
        problems += check_upl(args.upl, so_names)
        if args.source_clone is not None:
            expected = render_header(read_soc_table(args.source_clone), staged, tag, commit)
            if norm(args.out.read_text(encoding="utf-8")) != expected:
                problems.append(f"header out of date: {args.out} (regenerate with GenerateQualcommSocTable.bat)")
        if problems:
            die_list("Qualcomm NPU staging drift", problems)
        print(f"[ok] {args.out.name} matches disk architectures {sorted(staged)}; UPL copy set matches disk")
        return

    if args.source_clone is None or not args.litert_tag or not args.litert_commit:
        sys.exit("[X] --source-clone, --litert-tag and --litert-commit are required to generate the header")
    rows = read_soc_table(args.source_clone)
    problems = check_upl(args.upl, so_names)
    if problems:
        die_list("fix the UPL before regenerating", problems)
    write_staged(args.out, render_header(rows, staged, args.litert_tag, args.litert_commit))
    kept = sum(1 for arch in rows.values() if arch in staged)
    print(f"[ok] wrote {args.out} ({kept} staged rows, architectures {sorted(staged)})")
    dropped = [f"{model} (Hexagon V{arch})" for model, arch in sorted(rows.items()) if arch not in staged]
    if dropped:
        print(f"[info] {len(dropped)} entries dropped because their Hexagon architecture is not staged:")
        for d in dropped:
            print(f"      {d}")


if __name__ == "__main__":
    main()
