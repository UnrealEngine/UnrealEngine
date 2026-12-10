#!/bin/bash -f
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

project_dir=$(cd -- "$(dirname -- "$0")" && pwd)

engine_root=$(cd -- "${project_dir}/../../../.." && pwd)
project_argument=()
if [[ ! -f "${engine_root}/Engine/Build/BatchFiles/RunUBT.sh" ]]; then
	if [[ -z "${UBA_ENGINE_ROOT:-}" ]]; then
		echo "UBA_ENGINE_ROOT must be set to the directory that contains Engine/" >&2
		exit 1
	fi
	engine_root=${UBA_ENGINE_ROOT}
	project_argument=(-Project="${project_dir}/Uba.uproject")
fi

run_ubt="${engine_root}/Engine/Build/BatchFiles/RunUBT.sh"
if [[ ! -f "${run_ubt}" ]]; then
	echo "${run_ubt} not found" >&2
	exit 1
fi

config=${1:-Shipping}
options=""

# macOS bash 3.2 has no ${config,,}
if [[ "$(echo "${config}" | tr '[:upper:]' '[:lower:]')" = "debug" ]]; then
	options="-EnableTSan"
fi

echo "=== Building Targets ==="

bash "${run_ubt}" "${project_argument[@]}" -NoUba -NoUbaLocal -NoSNDBS -NoXGE -novfs \
	-Target="UbaAgent Mac $config $options" \
	-Target="UbaCli Mac $config $options" \
	-Target="UbaDetours Mac $config" \
	-Target="UbaHost Mac $config" \
	-Target="UbaTest Mac $config $options" \
	-Target="UbaTestApp Mac $config" \
	-Target="UbaObjTool Mac $config" \
	-Target="UbaCacheService Mac $config" \
	-Target="UbaCoordinatorHorde Mac $config $options" || exit $?

if [[ ${#project_argument[@]} -eq 0 ]]; then
	echo "=== Reconciling artifacts ==="
	# Edits only. The test binaries, UbaNinja and a local UbaVisualizer build land in the same directory and are deliberately not in the depot, so adds are left to whoever means to ship one
	(cd "${engine_root}" && p4 reconcile -e Engine/Binaries/Mac/UnrealBuildAccelerator/...)
fi

echo "=== Done ==="
