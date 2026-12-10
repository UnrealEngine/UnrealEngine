#!/usr/bin/env bash
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# Convenience wrapper that symbolizes an EpicClang crash backtrace. Arguments
# (e.g. the crash file, or --help) are forwarded to the tool; with no file it
# reads the crash text from stdin.
set -euo pipefail

if ! command -v go >/dev/null 2>&1; then
	echo "Could not find 'go' on the path. Have you installed go? https://go.dev/doc/install" >&2
	exit 1
fi

# Point GOWORK at this module's workspace file so "go run" resolves the module
# and its shared packages without changing directory. Keeping the caller's
# working directory means a relative crash-file argument still resolves against
# it. GOWORK must be an absolute path, so derive one from this script's location.
export GOWORK="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/go.work"
exec go run epicgames.com/epicclang/Scripts/cmd/symbolize "$@"
