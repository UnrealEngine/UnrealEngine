# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Verify the AotHost build produced its cook-box deliverable set.

Layouts and halves (each half verifies independently):
  --aot-dir <dir>            LiteRT half at its in-tree home: LiteRtAot.dll +
                             LiteRt.dll (their SHA pin args, --litert-version
                             and --header/--header-source are required)
  --vendor-dir <dir>         Qualcomm half at its in-tree home: vendor plugin +
                             3 QAIRT DLLs (the QAIRT SHA pin args are required)
  --stage-dir <dir>          one flat dir (dev stage); select half(s) with
                             --only litert|qualcomm|both (default both). Each
                             selected half keeps its required args: the three
                             QAIRT SHA pins for the Qualcomm half, and
                             --litert-version for the LiteRT half (whose built
                             DLLs are hash-printed, not pinned, in a dev stage)
Pass one or both in-tree dirs; each verifies only its own half.

Checks, for every selected DLL: present + non-empty, PE machine is x64, and the
import closure (regular AND delay-load imports) stays inside a per-DLL allowed
map -- LiteRT-origin DLLs may not silently grow a dependency nobody stages.
The 3 QAIRT DLLs must match their manifest SHA pins (the SDK is an external
input; the pins say WHICH SDK is acceptable). At their IN-TREE homes the 2
AotHost-built DLLs must match their golden-build manifest pins -- they are
submitted as trusted artifacts with no CI rebuild-and-compare, so the pins are
the only byte-level check that the submitted DLLs came from the documented
build. In a --stage-dir dev stage they are fresh local builds (never
byte-comparable to the golden pins) and are hash-printed. LiteRtAot.dll
must additionally export the complete C ABI and embed the manifest's LiteRT
version string. The vendor plugin's SHA256 is printed (pinned in its own CL).
The in-tree LiteRT half also checks the staged consumer header (--header)
byte-matches the wrapper source it was staged from (--header-source): an
edited-but-not-restaged LiteRtAot.h would compile consumers against a
contract the pinned DLL does not implement.

PE parsing is stdlib-only (no dumpbin: the verifier must run outside a VS
environment). Run via VerifyArtifacts.bat AotHost / AotHostQualcomm.
"""

import argparse
import hashlib
import re
import struct
import sys
from pathlib import Path
from typing import NoReturn

# Windows system/CRT DLLs a self-contained release binary may import.
SYSTEM_IMPORT_PATTERNS = [
    r"api-ms-win-.*\.dll",
    r"kernel32\.dll", r"user32\.dll", r"advapi32\.dll", r"shell32\.dll",
    r"ole32\.dll", r"oleaut32\.dll", r"shlwapi\.dll", r"ws2_32\.dll",
    r"bcrypt\.dll", r"crypt32\.dll", r"dbghelp\.dll", r"ntdll\.dll",
    r"ucrtbase\.dll", r"vcruntime140(_\w+)?\.dll", r"msvcp140(_\w+)?\.dll",
]
SYSTEM_RE = re.compile("|".join(f"(?:{p})" for p in SYSTEM_IMPORT_PATTERNS), re.I)
QNN_PEER_RE = re.compile(r"(?:qnn\w*|htpprepare|libcdsprpc)\.dll", re.I)

# (name, home key, extra allowed imports beyond system) -- the closure evidence:
# LiteRT-origin DLLs must be self-contained except the vendor plugin's LiteRt.dll
# import; QAIRT DLLs may reference their own peers. NB the vendor plugin's QAIRT
# relationship is DYNAMIC (QNN DLLs are dlopen'd during compile, not imports), so
# import closure alone cannot show it -- see the QAIRT provenance notes.
DELIVERABLES = [
    ("LiteRtAot.dll", "aot", "none"),
    ("LiteRt.dll", "aot", "none"),
    ("LiteRtCompilerPlugin_Qualcomm.dll", "vendor", "litert"),
    ("QnnHtp.dll", "vendor", "qnn"),
    ("HtpPrepare.dll", "vendor", "qnn"),
    ("QnnSystem.dll", "vendor", "qnn"),
]
QAIRT_PINNED = ["QnnHtp.dll", "HtpPrepare.dll", "QnnSystem.dll"]
BUILT = ["LiteRtAot.dll", "LiteRt.dll", "LiteRtCompilerPlugin_Qualcomm.dll"]

# The complete C ABI of LiteRtAot.dll (LiteRtAot.h); a DLL missing any of these
# would pass import-closure checks yet fail at first use in the consumer.
ABI_EXPORTS = [
    "LiteRtAot_GetAbiVersion", "LiteRtAot_GetVersion", "LiteRtAot_Compile",
    "LiteRtAot_GetPluginManifest", "LiteRtAot_FreeBuffer",
    "LiteRtAot_FreeManifest", "LiteRtAot_FreeString",
    "LiteRtAot_SetMinLogSeverity",
]

IMAGE_FILE_MACHINE_AMD64 = 0x8664


def fail(msg: str) -> NoReturn:
    """Print an error to stderr and exit with code 1 (never returns)."""
    print(f"[X] {msg}", file=sys.stderr)
    sys.exit(1)


def sha256(path: Path) -> str:
    """Return the streaming SHA-256 hex digest of a file (1 MiB blocks)."""
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def normalize_sha256(value: str, label: str) -> str:
    """Lower-case and validate a 64-hex-char SHA-256 string; fail() if malformed."""
    value = value.strip().lower()
    if not re.fullmatch(r"[0-9a-f]{64}", value):
        fail(f"{label} is not a valid SHA-256 (TODO_FILL in the manifest?): {value!r}")
    return value


class PeInfo:
    """Machine type, regular/delay-load import DLL names, and exported names
    of one PE file.

    Raises ValueError or struct.error on a malformed or truncated file.
    """

    def __init__(self, path: Path):
        data = path.read_bytes()
        if data[:2] != b"MZ":
            raise ValueError("not a PE file (no MZ)")
        (pe_off,) = struct.unpack_from("<I", data, 0x3C)
        if data[pe_off:pe_off + 4] != b"PE\0\0":
            raise ValueError("bad PE signature")
        self.machine, num_sections = struct.unpack_from("<HH", data, pe_off + 4)
        (opt_size,) = struct.unpack_from("<H", data, pe_off + 20)
        opt_off = pe_off + 24
        (magic,) = struct.unpack_from("<H", data, opt_off)
        if magic not in (0x10B, 0x20B):
            raise ValueError(f"unknown optional-header magic 0x{magic:x}")
        dd_off = opt_off + (112 if magic == 0x20B else 96)
        # A directory slot only exists below NumberOfRvaAndSizes (the DWORD just
        # before the directory array); indexing past it reads section headers.
        (num_dirs,) = struct.unpack_from("<I", data, dd_off - 4)

        def directory_rva(index: int) -> int:
            if index >= num_dirs:
                return 0
            (rva,) = struct.unpack_from("<I", data, dd_off + index * 8)
            return rva

        sections = []
        sec_off = opt_off + opt_size
        for i in range(num_sections):
            s = sec_off + i * 40
            vsize, vaddr, rawsize, rawptr = struct.unpack_from("<IIII", data, s + 8)
            sections.append((vaddr, vsize, rawsize, rawptr))

        def rva_to_offset(rva: int) -> int:
            for vaddr, vsize, rawsize, rawptr in sections:
                if vaddr <= rva < vaddr + max(vsize, rawsize):
                    # Only bytes below SizeOfRawData exist in the file: the
                    # virtual-only tail (vsize > rawsize) and unbacked
                    # (rawptr == 0) sections would alias unrelated file bytes.
                    if rawptr == 0 or rva - vaddr >= rawsize:
                        raise ValueError(f"RVA 0x{rva:x} has no file-backed bytes")
                    off = rawptr + (rva - vaddr)
                    if off >= len(data):
                        raise ValueError(f"RVA 0x{rva:x} maps past EOF")
                    return off
            raise ValueError(f"RVA 0x{rva:x} maps to no section")

        def read_name(rva: int) -> str:
            off = rva_to_offset(rva)
            return data[off:data.index(b"\0", off)].decode("ascii")

        # Regular imports: directory[1], 20-byte descriptors, name at offset 12.
        self.imports = []
        import_rva = directory_rva(1)
        if import_rva:
            off = rva_to_offset(import_rva)
            while True:
                name_rva = struct.unpack_from("<IIIII", data, off)[3]
                if name_rva == 0:
                    break
                self.imports.append(read_name(name_rva))
                off += 20

        # Delay-load imports: directory[13], 32-byte descriptors, name at offset 4
        # (RVA per the modern v2/attribute-1 form; a VA-form descriptor would make
        # rva_to_offset fail loudly rather than silently skipping the check).
        self.delay_imports = []
        delay_rva = directory_rva(13)
        if delay_rva:
            off = rva_to_offset(delay_rva)
            while True:
                name_rva = struct.unpack_from("<II", data, off)[1]
                if name_rva == 0:
                    break
                self.delay_imports.append(read_name(name_rva))
                off += 32

        # Exported names: directory[0], NumberOfNames at +24, AddressOfNames
        # (an RVA array of name RVAs) at +32.
        self.exports = []
        export_rva = directory_rva(0)
        if export_rva:
            off = rva_to_offset(export_rva)
            (num_names,) = struct.unpack_from("<I", data, off + 24)
            (names_rva,) = struct.unpack_from("<I", data, off + 32)
            names_off = rva_to_offset(names_rva) if num_names else 0
            for i in range(num_names):
                (name_rva,) = struct.unpack_from("<I", data, names_off + i * 4)
                self.exports.append(read_name(name_rva))


def allowed(dll_import: str, extra: str) -> bool:
    """True if an imported DLL name is acceptable for the given extra-class."""
    if SYSTEM_RE.fullmatch(dll_import):
        return True
    if extra == "litert" and dll_import.lower() == "litert.dll":
        return True
    if extra == "qnn" and QNN_PEER_RE.fullmatch(dll_import):
        return True
    return False


def main():
    """Verify every AotHost deliverable at its staged home."""
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--stage-dir", type=Path, help="flat single-dir layout (dev stage)")
    ap.add_argument("--only", choices=["litert", "qualcomm", "both"], default="both",
                    help="half selection for --stage-dir (in-tree dirs select implicitly)")
    ap.add_argument("--aot-dir", type=Path, help="in-tree home of LiteRtAot.dll + LiteRt.dll")
    ap.add_argument("--vendor-dir", type=Path, help="in-tree home of the vendor dlopen set")
    ap.add_argument("--qnn-htp-sha", help="required when the Qualcomm half is verified")
    ap.add_argument("--htp-prepare-sha", help="required when the Qualcomm half is verified")
    ap.add_argument("--qnn-system-sha", help="required when the Qualcomm half is verified")
    ap.add_argument("--litert-aot-sha", help="required for the in-tree LiteRT half; unused "
                    "for --stage-dir (dev builds are hash-printed, not pinned)")
    ap.add_argument("--litert-sha", help="required for the in-tree LiteRT half; unused "
                    "for --stage-dir (dev builds are hash-printed, not pinned)")
    ap.add_argument("--litert-version", help="required when the LiteRT half is verified "
                    "(manifest LiteRT.GitTag without the leading v)")
    ap.add_argument("--header", type=Path, help="staged consumer ABI header; required for "
                    "the in-tree LiteRT half (a --stage-dir dev stage never stages it)")
    ap.add_argument("--header-source", type=Path,
                    help="the wrapper source --header was staged from (AotCApi)")
    ap.add_argument("--verbose", action="store_true", help="list every import")
    args = ap.parse_args()

    check_header = args.header is not None or args.header_source is not None
    if check_header and (args.header is None or args.header_source is None):
        fail("--header and --header-source must be passed together")

    flat = args.stage_dir is not None
    split = args.aot_dir is not None or args.vendor_dir is not None
    if flat == split:
        fail("pass either --stage-dir OR at least one of --aot-dir / --vendor-dir")
    homes = {}
    if flat:
        if args.only in ("litert", "both"):
            homes["aot"] = args.stage_dir
        if args.only in ("qualcomm", "both"):
            homes["vendor"] = args.stage_dir
    else:
        if args.aot_dir:
            homes["aot"] = args.aot_dir
        if args.vendor_dir:
            homes["vendor"] = args.vendor_dir
    for home in set(homes.values()):
        if not home.is_dir():
            fail(f"deliverable home does not exist: {home}")
    deliverables = [d for d in DELIVERABLES if d[1] in homes]
    if flat and "vendor" in homes and "aot" not in homes:
        # The vendor plugin imports LiteRt.dll: a Qualcomm-only flat stage must
        # carry it (staged by the build; its pin is owned by the LiteRT half).
        deliverables = deliverables + [("LiteRt.dll", "vendor", "none")]

    pins = {}
    if "vendor" in homes:
        for value, label, name in ((args.qnn_htp_sha, "--qnn-htp-sha", "QnnHtp.dll"),
                                   (args.htp_prepare_sha, "--htp-prepare-sha", "HtpPrepare.dll"),
                                   (args.qnn_system_sha, "--qnn-system-sha", "QnnSystem.dll")):
            if value is None:
                fail(f"{label} is required when the Qualcomm half is verified")
            pins[name] = normalize_sha256(value, label)
    if "aot" in homes:
        # Golden-build pins bind the submitted IN-TREE bytes to the documented
        # build. A dev stage is a fresh local build and never byte-matches the
        # golden pins (PE timestamp, debug GUID), so its built DLLs are
        # hash-printed instead of pinned (the vendor-plugin model).
        if not flat:
            for value, label, name in ((args.litert_aot_sha, "--litert-aot-sha", "LiteRtAot.dll"),
                                       (args.litert_sha, "--litert-sha", "LiteRt.dll")):
                if value is None:
                    fail(f"{label} is required when the in-tree LiteRT half is verified")
                # TODO_FILL still fails (below) but first prints the built hash
                # to paste -- the golden-build discovery flow.
                pins[name] = (None if value.strip().upper() == "TODO_FILL"
                              else normalize_sha256(value, label))
            if not check_header:
                fail("--header/--header-source are required when the in-tree LiteRT "
                     "half is verified")
        if not args.litert_version:
            fail("--litert-version is required when the LiteRT half is verified")

    total_fail = 0

    # 1. Every selected DLL present and non-empty at its home; I/O errors
    #    count as absent (is_file() only swallows a narrow errno subset).
    for name, home_key, _ in deliverables:
        p = homes[home_key] / name
        try:
            ok = p.is_file() and p.stat().st_size > 0
        except OSError:
            ok = False
        print(f"  {'[ok]' if ok else '[X]'} present            {name}")
        total_fail += 0 if ok else 1
    if total_fail:
        print(f"[X] AotHost: {total_fail} of {len(deliverables)} deliverables missing")
        sys.exit(1)

    # 2. Pinned DLLs (QAIRT SDK + AotHost golden build) match the manifest;
    #    the not-yet-pinned vendor plugin reports its hash. I/O errors (a DLL
    #    still held by a build step, a dropped share) report per-DLL like
    #    every other failure instead of aborting the run.
    for name, home_key, _ in deliverables:
        try:
            got = sha256(homes[home_key] / name)
        except OSError as e:
            print(f"  [X] unreadable         {name}  {e}")
            total_fail += 1
            continue
        if name in pins:
            if pins[name] is None:
                print(f"  [X] pinned SHA          {name}  pin is TODO_FILL -- built "
                      f"sha256 {got}; paste into VersionManifest.txt")
                total_fail += 1
                continue
            ok = got == pins[name]
            detail = f"sha {got[:12]}..{'ok' if ok else f' != pin {pins[name][:12]}..'}"
            kind = "QAIRT SHA " if name in QAIRT_PINNED else "pinned SHA"
            print(f"  {'[ok]' if ok else '[X]'} {kind}         {name}  {detail}")
            total_fail += 0 if ok else 1
        else:
            print(f"  [--] built SHA          {name}  sha256 {got}")

    # 3. Per-DLL: x64 machine + import closure (regular + delay-load).
    for name, home_key, extra in deliverables:
        # ValueError covers PeInfo's structural checks plus unterminated or
        # non-ascii names; struct.error covers reads past EOF in a truncated
        # file; OSError covers unreadable files (sharing violations, dropped
        # shares). Report as a normal [X] failure and keep verifying the rest.
        try:
            pe = PeInfo(homes[home_key] / name)
        except OSError as e:
            print(f"  [X] unreadable         {name}  {e}")
            total_fail += 1
            continue
        except (struct.error, ValueError) as e:
            print(f"  [X] malformed PE       {name}  {e}")
            total_fail += 1
            continue
        if pe.machine != IMAGE_FILE_MACHINE_AMD64:
            print(f"  [X] machine            {name} is 0x{pe.machine:x}, not x64")
            total_fail += 1
            continue
        all_imports = pe.imports + pe.delay_imports
        rogue = [n for n in all_imports if not allowed(n, extra)]
        ok = not rogue
        print(f"  {'[ok]' if ok else '[X]'} x64+closure        {name}  "
              f"{len(pe.imports)} imports + {len(pe.delay_imports)} delay-load, "
              f"{len(rogue)} outside the allowed map")
        if args.verbose:
            for n in sorted(all_imports):
                print(f"           + {n}")
        for n in rogue:
            print(f"           X disallowed import: {n}")
        total_fail += 0 if ok else 1

        # 4. LiteRtAot.dll only: complete C ABI export set + the embedded
        #    LiteRT version string matching the manifest tag.
        if name == "LiteRtAot.dll":
            missing = [e for e in ABI_EXPORTS if e not in pe.exports]
            ok = not missing
            extra = len([e for e in pe.exports if e not in ABI_EXPORTS])
            print(f"  {'[ok]' if ok else '[X]'} ABI exports        {name}  "
                  f"{len(ABI_EXPORTS) - len(missing)}/{len(ABI_EXPORTS)} required"
                  f"{f' (+{extra} from linked LiteRT statics)' if extra else ''}")
            for e in missing:
                print(f"           X missing export: {e}")
            total_fail += 0 if ok else 1
            token = f"LiteRT-{args.litert_version}".encode("ascii")
            try:
                ok = token in (homes[home_key] / name).read_bytes()
            except OSError as e:
                print(f"  [X] version string     {name}  unreadable: {e}")
                total_fail += 1
            else:
                print(f"  {'[ok]' if ok else '[X]'} version string     {name}  {token.decode()}")
                total_fail += 0 if ok else 1

    # 5. Staged consumer header byte-matches its wrapper source. I/O errors
    #    (missing file included) report like every other failure.
    if check_header:
        try:
            ok = args.header.read_bytes() == args.header_source.read_bytes()
        except OSError as e:
            print(f"  [X] header             {e}")
            total_fail += 1
        else:
            print(f"  {'[ok]' if ok else '[X]'} header identity    {args.header.name}  "
                  f"{'byte-matches' if ok else 'differs from'} {args.header_source}")
            total_fail += 0 if ok else 1

    if total_fail:
        print(f"[X] AotHost: {total_fail} check(s) failed")
        sys.exit(1)
    pinned = sum(1 for name, _, _ in deliverables if name in pins)
    print(f"[ok] AotHost: all {len(deliverables)} deliverable(s) present, x64, "
          f"closure-clean; {pinned} of {len(deliverables)} SHA-pinned")


if __name__ == "__main__":
    main()
