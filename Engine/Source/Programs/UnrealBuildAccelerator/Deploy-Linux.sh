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

if [[ "${config,,}" = "debug" ]]; then
	options="-EnableTSan"
fi

echo "=== Building Targets ==="

bash "${run_ubt}" "${project_argument[@]}" -NoUba -NoUbaLocal -NoSNDBS -NoXGE -novfs \
	-Target="UbaAgent Linux $config $options" \
	-Target="UbaCli Linux $config $options" \
	-Target="UbaDetours Linux $config" \
	-Target="UbaHost Linux $config" \
	-Target="UbaTest Linux $config $options" \
	-Target="UbaTestApp Linux $config" \
	-Target="UbaCacheService Linux $config" \
	-Target="UbaCoordinatorHorde Linux $config $options" || exit $?

if [[ ${#project_argument[@]} -eq 0 ]]; then
	echo "=== Reconciling artifacts ==="
	(cd "${engine_root}" && p4 reconcile Engine/Binaries/Linux/UnrealBuildAccelerator/...)
fi

echo "=== Done ==="

