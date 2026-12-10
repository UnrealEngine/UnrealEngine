#!/usr/bin/env bash
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# Convenience wrapper that builds the EpicClang toolchain. Any arguments are
# forwarded to the build tool (run with --help to see the actions and flags).
set -euo pipefail

if ! command -v go >/dev/null 2>&1; then
	echo "Could not find 'go' on the path. Have you installed go? https://go.dev/doc/install" >&2
	exit 1
fi

# Point GOWORK at this module's workspace file so "go run" resolves the build
# command package and its shared packages from any directory, without changing
# the working directory. GOWORK must be an absolute path, so derive one from this
# script's location.
export GOWORK="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/go.work"
exec go run epicgames.com/epicclang/Scripts/cmd/build "$@"
