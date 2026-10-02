#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Builds libfbxsdk_ue.so, the Linux FBX SDK library UE links: libfbxsdk.a linked with UE's libxml2
# and zlib, exporting only the FBX API (libfbxsdk.ver). Autodesk's libfbxsdk.so leaves its libxml2
# and zlib references for the host process to satisfy from the global symbol scope.
#
# Run whenever the bundled FBX SDK, libxml2 or zlib is updated:
#
#   1. p4 edit libfbxsdk.ver and libfbxsdk_ue.so  # both are read-only once synced
#   2. python3 GenerateLinuxVersionScript.py      # refresh libfbxsdk.ver from the vendor .so
#   3. ./BuildLinuxShim.sh                        # relink libfbxsdk_ue.so
#
# x86_64 only, the only Linux architecture the FBX SDK ships.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ENGINE_DIR="$(cd "$SCRIPT_DIR/../../.." && pwd)"

FBX_VERSION="2020.2"
ARCH="x86_64-unknown-linux-gnu"

FBX_LIB_DIR="$SCRIPT_DIR/$FBX_VERSION/lib/gcc/$ARCH/release"
FBX_ARCHIVE="$FBX_LIB_DIR/libfbxsdk.a"
VERSION_SCRIPT="$FBX_LIB_DIR/libfbxsdk.ver"

XML2_ARCHIVE="$ENGINE_DIR/Source/ThirdParty/libxml2/libxml2-2.9.10/lib/$ARCH/libxml2.a"
ZLIB_ARCHIVE="$ENGINE_DIR/Source/ThirdParty/zlib/1.3/lib/Unix/$ARCH/Release/libz.a"

OUTPUT_DIR="$ENGINE_DIR/Binaries/ThirdParty/FBX/$FBX_VERSION/Linux/$ARCH"
OUTPUT_SO="$OUTPUT_DIR/libfbxsdk_ue.so"
SONAME="libfbxsdk_ue.so"

for REQUIRED in "$FBX_ARCHIVE" "$VERSION_SCRIPT" "$XML2_ARCHIVE" "$ZLIB_ARCHIVE"; do
	if [ ! -f "$REQUIRED" ]; then
		echo "ERROR: missing input: $REQUIRED" >&2
		if [ "$REQUIRED" = "$VERSION_SCRIPT" ]; then
			echo "       run GenerateLinuxVersionScript.py first" >&2
		fi
		exit 1
	fi
done

# Use the same toolchain UBT does, so the result does not depend on whatever the host has installed, and
# pick it in the same order (LinuxPlatformSDK): the AutoSDK copy if there is one, then LINUX_MULTIARCH_ROOT,
# then the in-tree copy. The version is the one named in Engine/Config/Linux/Linux_SDK.json.
SDK_VERSION="$(sed -n 's/.*"MainVersion"[^"]*"\([^"]*\)".*/\1/p' "$ENGINE_DIR/Config/Linux/Linux_SDK.json")"
if [ -z "$SDK_VERSION" ]; then
	echo "ERROR: no MainVersion in Engine/Config/Linux/Linux_SDK.json" >&2
	exit 1
fi
AUTOSDK_CLANG="${UE_SDKS_ROOT:-}/HostLinux/Linux_x64/$SDK_VERSION/$ARCH/bin/clang++"
INTREE_CLANG="$ENGINE_DIR/Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64/$SDK_VERSION/$ARCH/bin/clang++"
if [ -n "${UE_SDKS_ROOT:-}" ] && [ -x "$AUTOSDK_CLANG" ]; then
	CLANG="$AUTOSDK_CLANG"
elif [ -n "${LINUX_MULTIARCH_ROOT:-}" ]; then
	CLANG="$LINUX_MULTIARCH_ROOT/$ARCH/bin/clang++"
	if [ ! -x "$CLANG" ]; then
		echo "ERROR: LINUX_MULTIARCH_ROOT is set but $CLANG does not exist" >&2
		exit 1
	fi
elif [ -x "$INTREE_CLANG" ]; then
	CLANG="$INTREE_CLANG"
else
	echo "ERROR: no UE Linux toolchain $SDK_VERSION found. Install it under UE_SDKS_ROOT (AutoSDK) or" >&2
	echo "       Engine/Extras/ThirdPartyNotUE/SDKs, or set LINUX_MULTIARCH_ROOT." >&2
	exit 1
fi
echo "Using compiler: $CLANG"
SYSROOT="$(cd "$(dirname "$CLANG")/.." && pwd)"
# The checks below rely on nm printing symbol versions, which older host binutils do not.
NM="$(dirname "$CLANG")/$ARCH-nm"
if [ ! -x "$NM" ]; then
	echo "ERROR: $NM not found next to the compiler" >&2
	exit 1
fi

mkdir -p "$OUTPUT_DIR"

# --whole-archive on the SDK: nothing here references it, so without this the linker would keep none
# of it. libxml2/zlib are linked normally, so only the parts FBX actually calls come in, and the
# version script then makes every one of their symbols local.
LINKED_SO="$OUTPUT_SO.tmp"
STREAMS_OBJ="$OUTPUT_SO.streams.o"
trap 'rm -f "$LINKED_SO" "$STREAMS_OBJ"' EXIT

# libfbxsdk.a uses the pre-C++11 std::string ABI, so the stream constructors have to as well.
"$CLANG" -c -fPIC -O2 \
	-target "$ARCH" --sysroot="$SYSROOT" -stdlib=libstdc++ -D_GLIBCXX_USE_CXX11_ABI=0 \
	-o "$STREAMS_OBJ" "$SCRIPT_DIR/LinuxShimStreams.cpp"

"$CLANG" -shared -fPIC \
	-target "$ARCH" --sysroot="$SYSROOT" -fuse-ld=lld \
	-B"$SYSROOT/usr/lib" -B"$SYSROOT/usr/lib64" -L"$SYSROOT/usr/lib" -L"$SYSROOT/usr/lib64" \
	-o "$LINKED_SO" \
	-Wl,-soname,"$SONAME" \
	-Wl,--version-script="$VERSION_SCRIPT" \
	"$STREAMS_OBJ" \
	-Wl,--whole-archive "$FBX_ARCHIVE" -Wl,--no-whole-archive \
	"$XML2_ARCHIVE" \
	"$ZLIB_ARCHIVE" \
	-lstdc++ -lpthread -ldl -lm

# Everything exported has to come from the version script's global list, which keeps libxml2/zlib private.
# The other direction needs no check: lld fails the link if the list names a symbol nothing defines, so a
# stale libfbxsdk.ver stops the build.
EXPORTS=$("$NM" -D --defined-only -P "$LINKED_SO" | awk '{sub(/@.*/,"",$1); print $1}' | sort -u)
UNEXPECTED=$(comm -23 <(echo "$EXPORTS") <(sed -n 's/^\t\t\([^*].*\);$/\1/p' "$VERSION_SCRIPT" | sort -u) | wc -l)
if [ "$UNEXPECTED" -ne 0 ]; then
	echo "ERROR: the linked library exports $UNEXPECTED symbols that are not in $VERSION_SCRIPT" >&2
	rm -f "$LINKED_SO"
	exit 1
fi

# Imports have to be versioned, i.e. bound to one of the libraries linked above, so that nothing, libxml2
# and zlib included, is left for the global scope. An unversioned libstdc++ symbol is one the sysroot's
# libstdc++ lacks, so a host with the same libstdc++ would fail to resolve it. Weak imports count too, apart
# from the profiling and transactional-memory hooks the C runtime start files reference in every library.
UNBOUND=$("$NM" -D --undefined-only -P "$LINKED_SO" | awk '($2=="U" || $2=="w") && $1 !~ /@/ \
	&& $1 != "__gmon_start__" && $1 != "_ITM_registerTMCloneTable" && $1 != "_ITM_deregisterTMCloneTable" {print $1}')
if [ -n "$UNBOUND" ]; then
	echo "ERROR: the linked library leaves these symbols for the global scope:" >&2
	echo "$UNBOUND" >&2
	rm -f "$LINKED_SO"
	exit 1
fi
mv "$LINKED_SO" "$OUTPUT_SO"
echo "wrote $OUTPUT_SO"
echo "exports $(echo "$EXPORTS" | wc -l) symbols, all from the version script"
