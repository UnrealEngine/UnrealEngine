#!/bin/bash

# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# AutoSDK install hook for the Linux-hosted Linux toolchain.
#
# The depot carries this toolchain as a .tar.gz rather than as an unpacked tree.
# The sysroot holds 16 pairs of headers whose names differ only in case, and a
# case-insensitive depot can store only one of each pair. This hook extracts the
# archive into the directory an unpacked tree would have occupied, leaving
# <autoSDKRoot>/<version>/<triple>/... unchanged for everything downstream.
#
# $1 is the desired AutoSDK level (BUILD/PACKAGE/RUN/FULL), which this hook
# deliberately ignores. A compiler is all or nothing.

CURRENT_FOLDER=$(cd "$(dirname "$BASH_SOURCE")" ; pwd)
echo "$CURRENT_FOLDER"

TOOLCHAIN_VERSION=$(basename "$CURRENT_FOLDER")
ARCHIVE="$CURRENT_FOLDER/native-linux-$TOOLCHAIN_VERSION.tar.gz"

if [ ! -f "$ARCHIVE" ]; then
	echo "ERROR: toolchain archive not found at '$ARCHIVE'" >&2
	exit 1
fi

# The tarball's single top-level entry is the version directory and we are already
# standing in it, so that component is stripped rather than nested.
echo "Extracting $TOOLCHAIN_VERSION"
if ! tar xzf "$ARCHIVE" -C "$CURRENT_FOLDER" --strip-components=1; then
	echo "ERROR: extracting '$ARCHIVE' failed" >&2
	exit 1
fi

# The framework only checks that OutputEnvVars.txt appeared, so confirm the
# payload arrived too rather than leaving a partial extract to surface later as a
# confusing compile error.
if [ ! -f "$CURRENT_FOLDER/ToolchainVersion.txt" ]; then
	echo "ERROR: extraction finished but '$CURRENT_FOLDER/ToolchainVersion.txt' is missing" >&2
	exit 1
fi

OUTPUT_ENV_VARS_FOLDER="$CURRENT_FOLDER/.."
rm "$OUTPUT_ENV_VARS_FOLDER/OutputEnvVars.txt" 2> /dev/null

# set new LINUX_MULTIARCH_ROOT that supersedes it. AutoSDK treats the file's
# presence as a successful install, so a failed write must not leave one behind.
if ! echo LINUX_MULTIARCH_ROOT="$CURRENT_FOLDER" > "$OUTPUT_ENV_VARS_FOLDER/OutputEnvVars.txt"; then
	rm -f "$OUTPUT_ENV_VARS_FOLDER/OutputEnvVars.txt"
	echo "ERROR: could not write '$OUTPUT_ENV_VARS_FOLDER/OutputEnvVars.txt'" >&2
	exit 1
fi

# support old branches that expect this file in a different location.
cp "$OUTPUT_ENV_VARS_FOLDER/OutputEnvVars.txt" "$CURRENT_FOLDER"
