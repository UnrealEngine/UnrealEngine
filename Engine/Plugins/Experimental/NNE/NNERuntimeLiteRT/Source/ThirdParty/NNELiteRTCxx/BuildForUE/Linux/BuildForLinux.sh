#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.

# Linux (x86_64 + arm64) build of NNELiteRTCxx -- LiteRT's consumer-link sources, static-linked
# into NNERuntimeLiteRT via PublicAdditionalLibraries (see ../../NNELiteRTCxx.Build.cs).
# Mirrors the sibling Android bat; versions come from Source/ExternalBuild/VersionManifest.txt.
# BuildCMakeLib uses the engine's Linux toolchain with -DBUILD_WITH_LIBCXX=1 (bundled clang + libc++) to match the consumer.
# arm64 is cross-compiled.
#
# Usage: BuildForLinux.sh [<arch>...]   (default: x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi)
#
# Layout:
#   <MODULE>/litert/                      source tree (.cc + .h), shared with Win64/Android
#   <MODULE>/<version>/CMakeLists.txt      references ../litert/ for sources
#   <MODULE>/<version>/lib/Linux/<arch>/Release/libNNELiteRTCxx.a   build output

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODULE_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
THIRDPARTY_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
ENGINE_ROOT="$(cd "$SCRIPT_DIR/../../../../../../../../.." && pwd)"
MANIFEST="$SCRIPT_DIR/../../../../ExternalBuild/VersionManifest.txt"

ARCHITECTURES=("$@")
if [ ${#ARCHITECTURES[@]} -eq 0 ]; then
	ARCHITECTURES=(x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi)
fi
for ARCH in "${ARCHITECTURES[@]}"; do
	case "$ARCH" in
		x86_64-unknown-linux-gnu|aarch64-unknown-linux-gnueabi) ;;
		*) echo "[X] Unsupported architecture '$ARCH' (x86_64-unknown-linux-gnu | aarch64-unknown-linux-gnueabi)." 1>&2; exit 1 ;;
	esac
done

Manifest()
{
	local Value
	Value="$(grep -m1 "^$1=" "$MANIFEST" | cut -d= -f2- | sed 's/[[:space:]]*$//')" || true
	if [ -z "$Value" ]; then
		echo "[X] $1 missing from $MANIFEST" 1>&2
		exit 1
	fi
	echo "$Value"
}

# Locate the engine's Linux clang SDK -- the CMake toolchain reads LINUX_MULTIARCH_ROOT from the
# environment. Honor an existing value; else the engine-pinned version under AutoSDK or Extras.
if [ -z "${LINUX_MULTIARCH_ROOT:-}" ]; then
	SDK_VERSION="$(python3 "$ENGINE_ROOT/Build/BatchFiles/Linux/GetLinuxSDKVersion.py")"
	for SDK_ROOT in "${UE_SDKS_ROOT:-}/HostLinux/Linux_x64/$SDK_VERSION" "$ENGINE_ROOT/Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64/$SDK_VERSION"; do
		if [ -d "$SDK_ROOT/x86_64-unknown-linux-gnu" ]; then
			export LINUX_MULTIARCH_ROOT="$SDK_ROOT"
			break
		fi
	done
	if [ -z "${LINUX_MULTIARCH_ROOT:-}" ]; then
		echo "[X] Linux SDK $SDK_VERSION not found under UE_SDKS_ROOT or Engine/Extras; set LINUX_MULTIARCH_ROOT." 1>&2
		exit 1
	fi
fi
echo "Using LINUX_MULTIARCH_ROOT=$LINUX_MULTIARCH_ROOT"
for ARCH in "${ARCHITECTURES[@]}"; do
	if [ ! -d "$LINUX_MULTIARCH_ROOT/$ARCH" ]; then
		echo "[X] $LINUX_MULTIARCH_ROOT has no $ARCH sysroot." 1>&2
		exit 1
	fi
done

# LITERT_VERSION tracks the LiteRT release (GitTag minus 'v').
LITERT_VERSION="$(Manifest LiteRT.GitTag)"
LITERT_VERSION="${LITERT_VERSION#v}"
VERSION_DIR="$MODULE_ROOT/$LITERT_VERSION"
ABSL_INCLUDE_DIR="$THIRDPARTY_ROOT/NNELiteRTAbseil/$(Manifest Abseil.Version)/include"
NNELITERT_INCLUDE_DIR="$THIRDPARTY_ROOT/NNELiteRT/Internal"

# Sanity-check the version dir + sibling includes before invoking CMake.
if [ ! -f "$VERSION_DIR/CMakeLists.txt" ]; then
	echo "[X] $VERSION_DIR/CMakeLists.txt not found. New LiteRT version?" 1>&2
	echo "    Create <module>/$LITERT_VERSION/CMakeLists.txt from the previous version dir and review" 1>&2
	echo "    NNELITERTCXX_SOURCES against litert_cc_sdk_srcs.txt in the SDK zip (manifest LiteRT.CcSdk.Url)." 1>&2
	exit 1
fi
if [ ! -d "$ABSL_INCLUDE_DIR/absl" ]; then
	echo "[X] Cannot find absl headers at $ABSL_INCLUDE_DIR." 1>&2
	exit 1
fi
if [ ! -d "$NNELITERT_INCLUDE_DIR/litert" ]; then
	echo "[X] Cannot find LiteRT C headers at $NNELITERT_INCLUDE_DIR." 1>&2
	exit 1
fi
if [ ! -d "$MODULE_ROOT/litert" ]; then
	echo "[X] Cannot find litert source tree at $MODULE_ROOT/litert." 1>&2
	exit 1
fi

CMAKE_ADDITIONAL_ARGUMENTS="-DBUILD_WITH_LIBCXX=1 -DCMAKE_CXX_STANDARD=20 -DCMAKE_POSITION_INDEPENDENT_CODE=TRUE -DBUILD_SHARED_LIBS=OFF -DABSL_INCLUDE_DIR=$ABSL_INCLUDE_DIR -DNNELITERT_INCLUDE_DIR=$NNELITERT_INCLUDE_DIR"
for ARCH in "${ARCHITECTURES[@]}"; do
	"$ENGINE_ROOT/Build/BatchFiles/RunUAT.sh" BuildCMakeLib -TargetPlatform=Linux -TargetArchitecture="$ARCH" \
		-TargetLib=NNELiteRTCxx -TargetLibVersion="$LITERT_VERSION" -TargetRootDir="$VERSION_DIR" -TargetLibSourcePath="$VERSION_DIR" \
		-TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -CMakeGenerator=NinjaBuild \
		-CMakeAdditionalArguments="$CMAKE_ADDITIONAL_ARGUMENTS" -SkipCreateChangelist -SkipCleanup
done

echo
echo "Build complete. Output:"
for ARCH in "${ARCHITECTURES[@]}"; do
	echo "  $VERSION_DIR/lib/Linux/$ARCH/Release/libNNELiteRTCxx.a"
done
