#!/bin/bash

# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# AutoSDK uninstall hook for the Linux-hosted Linux toolchain.
#
# The framework runs this for the installed version before installing a
# different one, so it has to leave the version directory as Perforce believes
# it to be. These scripts, the archive and Version.txt stay, and everything
# setup.sh extracted goes.
#
# This side has no uninstaller to delegate to, because setup.sh extracts an
# archive rather than running an installer. What to remove is therefore read
# back out of the archive, which stays correct on its own if the bundle layout
# changes instead of drifting from a list hard-coded here.

CURRENT_FOLDER=$(cd "$(dirname "$BASH_SOURCE")" ; pwd)
echo "$CURRENT_FOLDER"

TOOLCHAIN_VERSION=$(basename "$CURRENT_FOLDER")
ARCHIVE="$CURRENT_FOLDER/native-linux-$TOOLCHAIN_VERSION.tar.gz"

OUTPUT_ENV_VARS_FOLDER="$CURRENT_FOLDER/.."

# The environment file goes first. If anything below fails, AutoSDK then sees a
# missing OutputEnvVars.txt and treats the SDK as not installed rather than
# carrying on with a half-removed toolchain.
rm "$OUTPUT_ENV_VARS_FOLDER/OutputEnvVars.txt" 2> /dev/null
rm "$CURRENT_FOLDER/OutputEnvVars.txt" 2> /dev/null

if [ -f "$ARCHIVE" ]; then
	# setup.sh extracts with --strip-components=1, so what landed here is the
	# archive's second path component. "." and ".." are skipped, since removing
	# either would reach beyond this version directory. pipefail makes a
	# corrupt archive fail the hook rather than silently leaving the payload
	# behind.
	set -o pipefail
	if ! tar tzf "$ARCHIVE" | awk -F/ 'NF > 1 && $2 != "" && $2 != "." && $2 != ".." { print $2 }' | sort -u | while read -r ENTRY; do
		rm -rf "$CURRENT_FOLDER/$ENTRY" || exit 1
	done; then
		echo "ERROR: failed to remove the toolchain extracted from '$ARCHIVE'" >&2
		exit 1
	fi
else
	echo "WARNING: '$ARCHIVE' is missing, cannot tell what to remove" >&2
fi

exit 0
