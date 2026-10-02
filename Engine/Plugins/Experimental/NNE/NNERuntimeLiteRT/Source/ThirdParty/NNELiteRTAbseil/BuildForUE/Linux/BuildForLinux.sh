#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.

# Linux (x86_64 + arm64) build of the NNERuntimeLiteRT-vendored abseil-cpp.
# Mirrors the sibling Android bat; versions/tags come from Source/ExternalBuild/VersionManifest.txt.
# BuildCMakeLib uses the engine's Linux toolchain with -DBUILD_WITH_LIBCXX=1 (bundled clang + libc++), which the consumer
# link requires -- a host-compiler/libstdc++ build would not link into the UE module. arm64 is cross-compiled.
#
# Usage: BuildForLinux.sh [<arch>...]   (default: x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi)
#
# Pipeline:
#   0. Hash-verify the vendored source archive
#   1. Extract into <version>/src/
#   2. Patch ABSL_OPTION_INLINE_NAMESPACE_NAME -> Abseil.InlineNamespace, then verify
#   3. Build via BuildCMakeLib (Linux, <arch>, Release), once per architecture
#   4. Delete src/
#
# include/ is platform-neutral and refreshed by the Win64/Android bats; this script leaves it as-is.
#
# Output: <version>/lib/Linux/<arch>/Release/libabsl_*.a (~90 .a files per architecture)

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODULE_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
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

ABSL_VERSION="$(Manifest Abseil.Version)"
ZIP_NAME="$(Manifest Abseil.Archive)"
ZIP_SHA256="$(Manifest Abseil.Sha256)"
INLINE_NAMESPACE="$(Manifest Abseil.InlineNamespace)"
ZIP_PATH="$MODULE_ROOT/$ZIP_NAME"
VERSION_DIR="$MODULE_ROOT/$ABSL_VERSION"
UPSTREAM_TAG="lts_${ABSL_VERSION%%.*}"
EXTRACT_DIR_NAME="${ZIP_NAME%.zip}"

# Step 0 -- hash-verify the vendored archive (P4 is the source of truth; no re-fetch here).
if [ ! -f "$ZIP_PATH" ]; then
	echo "[X] Source archive not found: $ZIP_PATH" 1>&2
	exit 1
fi
echo "$ZIP_SHA256  $ZIP_PATH" | sha256sum --check --quiet || {
	echo "[X] SHA256 mismatch for $ZIP_PATH (manifest Abseil.Sha256)." 1>&2
	exit 1
}

# Step 1 -- extract into <version>/src/, clearing stale dirs from an interrupted run.
mkdir -p "$VERSION_DIR"
rm -rf "$VERSION_DIR/src" "$VERSION_DIR/$EXTRACT_DIR_NAME"
echo "Extracting $ZIP_NAME to src/ ..."
unzip -q "$ZIP_PATH" -d "$VERSION_DIR"
mv "$VERSION_DIR/$EXTRACT_DIR_NAME" "$VERSION_DIR/src"

# Step 2 -- patch options.h, then verify the define actually changed.
echo "Patching ABSL_OPTION_INLINE_NAMESPACE_NAME $UPSTREAM_TAG -> $INLINE_NAMESPACE ..."
sed -i "s/$UPSTREAM_TAG/$INLINE_NAMESPACE/g" "$VERSION_DIR/src/absl/base/options.h"
grep -q "#define ABSL_OPTION_INLINE_NAMESPACE_NAME $INLINE_NAMESPACE" "$VERSION_DIR/src/absl/base/options.h" || {
	echo "[X] namespace patch did not take: options.h does not define the tag $INLINE_NAMESPACE." 1>&2
	echo "    Upstream default no longer matches the derived \"$UPSTREAM_TAG\" -- check absl/base/options.h." 1>&2
	exit 1
}

# Step 3 -- build via BuildCMakeLib, once per architecture.
CMAKE_ADDITIONAL_ARGUMENTS="-DBUILD_WITH_LIBCXX=1 -DCMAKE_CXX_STANDARD=20 -DCMAKE_POSITION_INDEPENDENT_CODE=TRUE -DBUILD_SHARED_LIBS=OFF -DABSL_PROPAGATE_CXX_STD=ON -DABSL_ENABLE_INSTALL=ON"
for ARCH in "${ARCHITECTURES[@]}"; do
	if ! "$ENGINE_ROOT/Build/BatchFiles/RunUAT.sh" BuildCMakeLib -TargetPlatform=Linux -TargetArchitecture="$ARCH" \
		-TargetLib=NNELiteRTAbseil -TargetLibVersion="$ABSL_VERSION" -TargetRootDir="$VERSION_DIR" -TargetLibSourcePath="$VERSION_DIR/src" \
		-TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -IncludeOutputPath=include -CMakeGenerator=NinjaBuild \
		-CMakeAdditionalArguments="$CMAKE_ADDITIONAL_ARGUMENTS" -SkipCreateChangelist -SkipCleanup; then
		echo "BuildCMakeLib failed for $ARCH; leaving src/ in place for diagnosis." 1>&2
		exit 1
	fi
done

# Step 4 -- delete src/.
echo "Removing src/ ..."
rm -rf "$VERSION_DIR/src"

echo
echo "Build complete. Output:"
for ARCH in "${ARCHITECTURES[@]}"; do
	echo "  $VERSION_DIR/lib/Linux/$ARCH/Release/libabsl_*.a"
done
