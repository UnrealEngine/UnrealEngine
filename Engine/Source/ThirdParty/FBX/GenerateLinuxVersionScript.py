#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
"""
Generate libfbxsdk.ver, the linker version script BuildLinuxShim.sh applies to libfbxsdk_ue.so.

The export list is taken from Autodesk's prebuilt libfbxsdk.so, so libfbxsdk_ue.so is a drop-in
replacement for it, minus the C++ runtime symbols the vendor library re-exports and the header
template instantiations the archive does not define. Everything else, including the statically
linked libxml2 and zlib, is local.

Run it whenever the bundled FBX SDK is updated, after opening libfbxsdk.ver for edit, then rebuild
with BuildLinuxShim.sh.
--check exits non-zero if libfbxsdk.ver is missing or stale.
"""

import argparse
import os
import re
import struct
import sys
from pathlib import Path

FBX_ROOT = Path(__file__).resolve().parent
FBX_VERSION = "2020.2"
LINUX_ARCH = "x86_64-unknown-linux-gnu"
VER_FILENAME = "libfbxsdk.ver"
AR_MAGIC = b"!<arch>\n"

ENGINE_ROOT = FBX_ROOT.parents[2]
PREBUILT_SO = ENGINE_ROOT / "Binaries" / "ThirdParty" / "FBX" / FBX_VERSION / "Linux" / LINUX_ARCH / "libfbxsdk.so"
STATIC_ARCHIVE = FBX_ROOT / FBX_VERSION / "lib" / "gcc" / LINUX_ARCH / "release" / "libfbxsdk.a"
OUTPUT_VER = STATIC_ARCHIVE.with_name(VER_FILENAME)

# C++ runtime symbols the vendor .so re-exports; re-exporting them would invite interposition.
RUNTIME_PREFIXES = (
	"_ZGTt", "__cxa_", "__gxx_", "_Unwind_", "__gnu_cxx",
)
# Names in std or __gnu_cxx, including their typeinfo and vtables. St is std::, and Sa, Sb, Ss, Si, So and Sd
# abbreviate std::allocator, basic_string, string, istream, ostream and iostream.
STD_NAME = re.compile(r"_Z(?:T[ISVT]N?|NK?)?(?:S[tabsiod]|9__gnu_cxx)")
RUNTIME_EXACT = {"_init", "_fini", "_edata", "_end", "__bss_start"}


def fail(msg):
	sys.stderr.write(f"ERROR: {msg}\n")
	sys.exit(1)


def info(msg):
	sys.stdout.write(msg + "\n")


def is_runtime_symbol(name):
	"""True for C++ runtime / linker-generated symbols that must not be re-exported."""
	if name in RUNTIME_EXACT:
		return True
	# Prefix matches only: an FBX function whose parameters mention a std type is still FBX API.
	return name.startswith(RUNTIME_PREFIXES) or STD_NAME.match(name) is not None


# Parses .dynsym directly rather than running readelf, so this also runs on Windows.
def read_exported_dynsyms(path):
	"""Return the set of defined, externally visible symbol names in an ELF64 shared object."""
	data = path.read_bytes()
	if data[:4] != b"\x7fELF":
		fail(f"{path} is not an ELF file")
	if data[4] != 2:
		fail(f"{path} is not ELF64 (only 64-bit is supported)")
	if data[5] != 1:
		fail(f"{path} is not little-endian")

	# ELF64 header: e_shoff at 0x28, e_shentsize at 0x3A, e_shnum at 0x3C.
	(e_shoff,) = struct.unpack_from("<Q", data, 0x28)
	(e_shentsize, e_shnum) = struct.unpack_from("<HH", data, 0x3A)

	sections = []
	for index in range(e_shnum):
		base = e_shoff + index * e_shentsize
		# sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_addralign, sh_entsize
		fields = struct.unpack_from("<IIQQQQIIQQ", data, base)
		sections.append(fields)

	SHT_DYNSYM = 11
	dynsym = next((s for s in sections if s[1] == SHT_DYNSYM), None)
	if dynsym is None:
		fail(f"{path} has no .dynsym section")

	_, _, _, _, sym_off, sym_size, sym_link, _, _, sym_entsize = dynsym
	if sym_entsize == 0:
		fail(f"{path} has a malformed .dynsym (zero entry size)")

	strtab = sections[sym_link]
	str_off, str_size = strtab[4], strtab[5]
	strings = data[str_off:str_off + str_size]

	def name_at(offset):
		end = strings.find(b"\x00", offset)
		return strings[offset:end].decode("utf-8", "replace")

	exported = set()
	for index in range(sym_size // sym_entsize):
		base = sym_off + index * sym_entsize
		# Elf64_Sym: st_name, st_info, st_other, st_shndx, st_value, st_size
		(st_name, st_info, _st_other, st_shndx, _st_value, _st_size) = struct.unpack_from("<IBBHQQ", data, base)
		if st_shndx == 0:			# SHN_UNDEF - an import, not an export
			continue
		binding = st_info >> 4
		if binding not in (1, 2, 10):	# STB_GLOBAL, STB_WEAK, STB_GNU_UNIQUE
			continue
		if st_name == 0:
			continue
		# Strip any @VERSION / @@VERSION suffix; the shim's node is anonymous.
		exported.add(name_at(st_name).split("@", 1)[0])

	return exported


def read_archive_defined_symbols(path):
	"""Return the set of symbols a GNU ar archive defines, read from its symbol index."""
	data = path.read_bytes()
	if data[:len(AR_MAGIC)] != AR_MAGIC:
		fail(f"{path} is not a GNU ar archive (a Mach-O universal archive lives under lib/clang; the Linux one is under lib/gcc)")

	cursor = len(AR_MAGIC)
	# The symbol index is the first member, named "/" (32-bit offsets) or "/SYM64/" (64-bit).
	name = data[cursor:cursor + 16].decode("ascii", "replace").rstrip()
	size = int(data[cursor + 48:cursor + 58].decode("ascii", "replace").strip())
	body = cursor + 60

	if name == "/":
		offset_width, unpack = 4, ">I"
	elif name == "/SYM64/":
		offset_width, unpack = 8, ">Q"
	else:
		fail(f"{path} has no symbol index as its first member (found '{name}'); re-run ranlib on it")

	(count,) = struct.unpack_from(unpack, data, body)
	names_at = body + offset_width + count * offset_width
	blob = data[names_at:body + size]

	symbols = set()
	start = 0
	for _ in range(count):
		end = blob.find(b"\x00", start)
		if end < 0:
			break
		symbols.add(blob[start:end].decode("utf-8", "replace"))
		start = end + 1
	return symbols


def build_version_script(symbols):
	lines = [
		"/* Generated by Engine/Source/ThirdParty/FBX/GenerateLinuxVersionScript.py - do not edit. */",
		"/* Exports the FBX SDK API only, so the statically linked libxml2/zlib inside the shim */",
		"/* stay private and cannot be interposed by (or interpose) a system copy.              */",
		"{",
		"\tglobal:",
	]
	lines += [f"\t\t{name};" for name in sorted(symbols)]
	lines += [
		"\tlocal:",
		"\t\t*;",
		"};",
		"",
	]
	return "\n".join(lines)


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--check", action="store_true", help="fail if the .ver is missing or stale instead of writing it")
	args = parser.parse_args()

	if not PREBUILT_SO.is_file():
		fail(f"prebuilt library not found: {PREBUILT_SO}")
	if not STATIC_ARCHIVE.is_file():
		fail(f"static archive not found: {STATIC_ARCHIVE}")

	exported = read_exported_dynsyms(PREBUILT_SO)
	runtime_free = {name for name in exported if not is_runtime_symbol(name)}

	# An exact name the library does not define is a link error. The ones the archive lacks are
	# header template instantiations that consumers emit themselves.
	defined = read_archive_defined_symbols(STATIC_ARCHIVE)
	fbx_symbols = runtime_free & defined

	info(f"{PREBUILT_SO.name}: {len(exported)} exported")
	info(f"  {len(exported) - len(runtime_free)} C++ runtime symbols dropped")
	info(f"  {len(runtime_free) - len(fbx_symbols)} not defined by {STATIC_ARCHIVE.name} (header templates) dropped")
	info(f"  {len(fbx_symbols)} exported by the shim")

	contents = build_version_script(fbx_symbols)

	if args.check:
		if not OUTPUT_VER.is_file():
			fail(f"{OUTPUT_VER} is missing - regenerate with GenerateLinuxVersionScript.py")
		if OUTPUT_VER.read_text() != contents:
			fail(f"{OUTPUT_VER} is stale with respect to {PREBUILT_SO.name} - regenerate with GenerateLinuxVersionScript.py")
		info(f"{OUTPUT_VER.name} is up to date.")
		return

	OUTPUT_VER.parent.mkdir(parents=True, exist_ok=True)
	if OUTPUT_VER.exists() and not os.access(OUTPUT_VER, os.W_OK):
		fail(f"{OUTPUT_VER} is read-only - p4 edit it first")
	with open(OUTPUT_VER, "w", newline="\n") as f:
		f.write(contents)
	info(f"wrote {OUTPUT_VER}")


if __name__ == "__main__":
	main()
