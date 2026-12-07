#!/bin/bash

## Unreal Engine Build script for SDL3
## Copyright Epic Games, Inc. All Rights Reserved.

# This script builds the SDL3 libraries for x86-64 using the UE toolchain's clang and sysroot
# (for correct glibc symbol versions) while pulling in the host system's X11/Wayland/GL/etc.
# development headers and up-to-date kernel headers.
#
# This ensures the built libraries link cleanly against UE's toolchain sysroot regardless of
# which Linux distro you build on (Ubuntu 22.04, 24.04, etc.).
#
# It should not be used to build the libraries for distribution, use the docker script (RunMe.sh).
# But for debugging and development having them build quickly with full paths can be invaluable.
#
# Prerequisites: install the same dev packages the docker build uses:
#   sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev \
#     libxi-dev libxss-dev libxtst-dev libwayland-dev wayland-protocols libxkbcommon-dev \
#     libasound2-dev libpulse-dev libdbus-1-dev libudev-dev \
#     libgl-dev libgles-dev libegl-dev libdrm-dev libpipewire-0.3-dev
#
# Built libSDL libraries are in build directory

SCRIPT_DIR=$(dirname $(readlink -f "${BASH_SOURCE[0]}"))
export SDL_DIR=../../../SDL-gui-backend

# Parse arguments. By default SDL's test programs are not built (they are not
# shipped and just add build time); pass --tests to turn them on for local
# debugging.
SDL_TESTS=OFF
while [ $# -gt 0 ]; do
	case "$1" in
		--tests|-t)
			SDL_TESTS=ON
			;;
		-h|--help)
			echo "Usage: $(basename "$0") [--tests]"
			echo "  --tests, -t   Build the SDL3 test programs (default: off)"
			exit 0
			;;
		*)
			echo "Unknown argument: $1" >&2
			echo "Usage: $(basename "$0") [--tests]" >&2
			exit 1
			;;
	esac
	shift
done

export ARCH=$(uname -m)
mkdir -p $SCRIPT_DIR/build
pushd $SCRIPT_DIR/build

# Get num of cores
export CORES=$(getconf _NPROCESSORS_ONLN)
echo Using ${CORES} cores for building

# --- UE Toolchain Setup ---
# We use the UE cross-compilation toolchain's clang and sysroot to get:
#   - A clang version matching UE builds
#   - glibc 2.28 headers (Rocky 8) so we don't reference newer glibc symbols like
#     __isoc23_strtol, strlcpy, wcslcpy, etc. that exist in glibc 2.38+ (Ubuntu 24.04)
#
# The sysroot's kernel headers are stale (kernel ~4.18), so we create an overlay sysroot
# that replaces linux/, asm/, asm-generic/ with the host's versions. Multimedia dev headers
# (X11, Wayland, GL, etc.) are pulled from the host via -idirafter.

# This script builds x86_64, so it always wants the x86_64 host toolchain.
HOST_TRIPLE="x86_64-unknown-linux-gnu"

# Pick the latest v* toolchain under a parent dir that holds versioned subdirs
# (an in-tree SDK or an AutoSDK HostLinux/Linux_x64). Echoes the toolchain dir
# (the one containing bin/clang) if one is found, nothing otherwise.
find_versioned_toolchain() {
	local ParentDir=$1
	[ -d "$ParentDir" ] || return 1
	local VersionDir
	VersionDir=$(ls -d "${ParentDir}"/v[0-9]* 2>/dev/null | sort -V | tail -1)
	if [ -n "$VersionDir" ] && [ -x "${VersionDir}/${HOST_TRIPLE}/bin/clang" ]; then
		printf '%s\n' "${VersionDir}/${HOST_TRIPLE}"
		return 0
	fi
	return 1
}

# Resolve the UE toolchain the same way UBT's LinuxPlatformSDK does, trying each
# source in order and accepting the first that actually provides a working clang:
# an explicit multi-arch root, then AutoSDK under UE_SDKS_ROOT, then the in-tree
# SDK. Validating clang at each step (rather than committing to the first source
# that is merely set) means a stale LINUX_MULTIARCH_ROOT does not strand a good
# in-tree/AutoSDK toolchain. This keeps the script standalone (no dependency on
# the engine's SourceCodeToolchain.sh).
UE_TOOLCHAIN=""

# 1. Explicit multi-arch root, which points straight at a version dir. UBT sets
#    it with a trailing slash; normalize so a value without one still resolves.
if [ -n "$LINUX_MULTIARCH_ROOT" ]; then
	MULTIARCH_TOOLCHAIN="${LINUX_MULTIARCH_ROOT%/}/${HOST_TRIPLE}"
	if [ -x "${MULTIARCH_TOOLCHAIN}/bin/clang" ]; then
		UE_TOOLCHAIN="$MULTIARCH_TOOLCHAIN"
	fi
fi

# 2. AutoSDK layout: $UE_SDKS_ROOT/HostLinux/Linux_x64/v*/<triple>
if [ -z "$UE_TOOLCHAIN" ] && [ -n "$UE_SDKS_ROOT" ]; then
	UE_TOOLCHAIN=$(find_versioned_toolchain "${UE_SDKS_ROOT}/HostLinux/Linux_x64")
fi

# 3. In-tree SDK: Engine/Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64/v*/<triple>
if [ -z "$UE_TOOLCHAIN" ]; then
	UE_TOOLCHAIN=$(find_versioned_toolchain "${SCRIPT_DIR}/../../../../Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64")
fi

TEMP_SYSROOT=""
if [ -n "$UE_TOOLCHAIN" ] && [ -x "$UE_TOOLCHAIN/bin/clang" ]; then
	echo "Using UE toolchain: ${UE_TOOLCHAIN}"
	echo "  Clang: $($UE_TOOLCHAIN/bin/clang --version | head -1)"

	UE_CC="${UE_TOOLCHAIN}/bin/clang"
	UE_CXX="${UE_TOOLCHAIN}/bin/clang++"

	# Create an overlay sysroot:
	#   - Symlink glibc headers from UE sysroot (old glibc, no C23 symbols)
	#   - Copy kernel headers from host (up-to-date linux/, asm/, asm-generic/)
	TEMP_SYSROOT=$(mktemp -d)
	# Bail if mktemp failed: an empty TEMP_SYSROOT would turn the paths below into
	# writes against the host's real /usr/include instead of an isolated overlay.
	if [ -z "$TEMP_SYSROOT" ] || [ ! -d "$TEMP_SYSROOT" ]; then
		echo "ERROR: failed to create a temporary overlay sysroot via mktemp -d." >&2
		exit 1
	fi
	# Remove the overlay sysroot on any exit, including an early 'set -e' abort
	# from a failed build below (otherwise it would leak into the temp dir).
	trap 'rm -rf "$TEMP_SYSROOT"' EXIT
	mkdir -p "$TEMP_SYSROOT/usr/include"

	# Symlink all sysroot include entries
	for item in "$UE_TOOLCHAIN"/usr/include/*; do
		[ -e "$item" ] || continue
		ln -s "$item" "$TEMP_SYSROOT/usr/include/$(basename "$item")"
	done

	# Replace kernel headers with host versions. Warn clearly if a host header
	# dir is missing so the failure points here rather than at a cryptic
	# 'missing linux/*.h' error deep in the build.
	for kdir in linux asm-generic; do
		# Drop the stale symlink to the UE sysroot's kernel headers first, so a
		# missing host copy fails loudly on absent headers rather than silently
		# building against the stale headers this overlay exists to replace.
		rm -f "$TEMP_SYSROOT/usr/include/$kdir"
		if [ ! -d "/usr/include/$kdir" ]; then
			echo "WARNING: host kernel headers /usr/include/$kdir not found; the build will likely fail."
			echo "  Install your distro's kernel/libc dev headers (see prerequisites at the top of this script)."
			continue
		fi
		cp -a "/usr/include/$kdir" "$TEMP_SYSROOT/usr/include/$kdir"
	done
	# asm is under the multiarch dir on Debian/Ubuntu
	rm -f "$TEMP_SYSROOT/usr/include/asm"
	if [ -d /usr/include/x86_64-linux-gnu/asm ]; then
		cp -a /usr/include/x86_64-linux-gnu/asm "$TEMP_SYSROOT/usr/include/asm"
	elif [ -d /usr/include/asm ]; then
		cp -a /usr/include/asm "$TEMP_SYSROOT/usr/include/asm"
	else
		echo "WARNING: host asm headers not found under /usr/include; the build will likely fail."
		echo "  Install your distro's kernel/libc dev headers (see prerequisites at the top of this script)."
	fi

	# Symlink top-level sysroot dirs (lib, lib64, etc.)
	for dir in lib lib64 include etc; do
		if [ -d "$UE_TOOLCHAIN/$dir" ] && [ ! -e "$TEMP_SYSROOT/$dir" ]; then
			ln -s "$UE_TOOLCHAIN/$dir" "$TEMP_SYSROOT/$dir"
		fi
	done

	# Symlink usr/lib, usr/lib64, usr/share, etc. (needed for CRT files like Scrt1.o, crti.o)
	for dir in "$UE_TOOLCHAIN"/usr/*; do
		[ -e "$dir" ] || continue
		base=$(basename "$dir")
		if [ ! -e "$TEMP_SYSROOT/usr/$base" ]; then
			ln -s "$dir" "$TEMP_SYSROOT/usr/$base"
		fi
	done

	# Use the overlay sysroot for glibc headers, fall back to host for X11/Wayland/GL/etc.
	TOOLCHAIN_CFLAGS="--sysroot=${TEMP_SYSROOT} -idirafter /usr/include -idirafter /usr/include/x86_64-linux-gnu"
	# Use the host linker with host sysroot for cmake feature detection checks. The toolchain's
	# ld can't link against host shared libraries (libX11.so etc.) due to glibc version mismatch.
	# We pass --sysroot=/ to the linker to override the compile-time sysroot, so it finds the
	# host's CRT files and shared libs. This only affects cmake's try_compile tests - the actual
	# build produces static .a libraries (no linking).
	TOOLCHAIN_LDFLAGS="-fuse-ld=/usr/bin/ld --sysroot=/ -L/usr/lib/x86_64-linux-gnu -L/usr/lib"
	echo "  Overlay sysroot: ${TEMP_SYSROOT}"
else
	echo "WARNING: UE toolchain not found. Using system compiler."
	echo "  Libraries may reference glibc symbols too new for UE's sysroot."
	echo "  Set LINUX_MULTIARCH_ROOT or UE_SDKS_ROOT, or ensure Engine/Extras/ThirdPartyNotUE/SDKs/HostLinux is synced."
	UE_CC=""
	UE_CXX=""
	TOOLCHAIN_CFLAGS=""
	TOOLCHAIN_LDFLAGS=""
fi

BuildWithOptions()
{
	local BuildDir=$1
	local StaticLibName=$2
	local SdlLibName=$3
	local SdlDir=$4
	local Cflags="$5"
	shift 5
	local Options="$@"

	rm -rf $BuildDir
	mkdir -p $BuildDir
	pushd $BuildDir

	# Building with OGL breaks SDL_CreateWindow() on embedded devices w/o proper GL libraries
	#   http://lists.libsdl.org/pipermail/commits-libsdl.org/2017-September/001967.html
	if [[ ${ARCH} == 'aarch64' ]]; then
		Options+=' -DSDL_VIDEO_OPENGL=OFF'
	fi

	# Build with UE toolchain if available
	local CmakeToolchainOpts=""
	if [ -n "$UE_CC" ]; then
		CmakeToolchainOpts="-DCMAKE_C_COMPILER=${UE_CC} -DCMAKE_CXX_COMPILER=${UE_CXX}"
	fi

	# first build SDL3 lib
	# The overlay sysroot has no shared libraries for X11/Wayland/etc., so cmake's
	# try_compile link tests would fail and incorrectly disable features like XInput2.
	# Point cmake at the host's library directories so feature checks can link.
	set -x
	cmake $CmakeToolchainOpts $Options \
		-DCMAKE_LIBRARY_PATH="/usr/lib/x86_64-linux-gnu;/usr/lib" \
		-DCMAKE_EXE_LINKER_FLAGS="${TOOLCHAIN_LDFLAGS}" \
		-DCMAKE_C_FLAGS="${TOOLCHAIN_CFLAGS} ${Cflags}" $SdlDir
	set +x

	make -j${CORES}

	mv $StaticLibName ../$SdlLibName
	popd
}

set -e

OPTS=()
OPTS+=(-DSDL_STATIC=ON)
OPTS+=(-DSDL_SHARED=OFF)
OPTS+=(-DSDL_KMSDRM=OFF)
OPTS+=(-DSDL_TESTS=${SDL_TESTS})
# Match the backends in the docker build, which has no dev packages for these. Otherwise they get picked up from
# the host and local testing runs a different SDL than the one that ships.
OPTS+=(-DSDL_IBUS=OFF)
OPTS+=(-DSDL_FRIBIDI=OFF)
OPTS+=(-DSDL_WAYLAND_LIBDECOR=OFF)
OPTS+=(-DSDL_SNDIO=OFF)
OPTS+=(-DSDL_LIBTHAI=OFF)

# build Debug with -fPIC so it's usable in any type of build
BuildWithOptions Debug            libSDL3.a  libSDL3_fPIC_Debug.a ${SDL_DIR}      "-gdwarf-4 -fPIC"  -DCMAKE_BUILD_TYPE=Debug   -DSDL_STATIC_PIC=ON    "${OPTS[@]}"
BuildWithOptions Release          libSDL3.a  libSDL3.a            ${SDL_DIR}      "-gdwarf-4"        -DCMAKE_BUILD_TYPE=Release                        "${OPTS[@]}"
BuildWithOptions ReleasePIC       libSDL3.a  libSDL3_fPIC.a       ${SDL_DIR}      "-gdwarf-4 -fPIC"  -DCMAKE_BUILD_TYPE=Release -DSDL_STATIC_PIC=ON    "${OPTS[@]}"

set +e

# The overlay sysroot is removed by the EXIT trap armed when it was created.

popd
(set -x; cp $SCRIPT_DIR/build/*.a $SCRIPT_DIR/../SDL-gui-backend/lib/Unix/x86_64-unknown-linux-gnu/)
