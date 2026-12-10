#!/bin/zsh
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# Builds the Mac SymsLib static libraries on a Mac with UAT BuildCMakeLib: x86_64 and arm64, Release and Debug, then
# merges each configuration into a universal library with lipo. The results keep the existing layout that
# SymsLib.Build.cs expects:
#   lib/Mac/libsyms.a    (Release)
#   lib/Mac/libsymsd.a   (Debug)
#
# Usage: BuildForMac.command [changelist]
#   The libraries are opened for edit in the given changelist, or in the default changelist if none is given.
#
# Requires Xcode (or its command line tools) for clang, make and lipo.
#
# Deployment target: 11.0, as the libraries have been built before. A library built for an older macOS links cleanly
# into anything newer, while one built for a newer macOS than a stream's deployment target makes ld warn. SymsLib is
# plain C and uses no recent macOS APIs. Set SYMSLIB_MACOS_DEPLOYMENT_TARGET to override.
# TODO: Confirm the deployment target with the Mac team; Engine/Config/Mac/Mac_SDK.json currently targets 15.00.

set -euo pipefail

SYMSLIB_ROOT=${0:a:h}
ENGINE_ROOT=${0:a:h:h:h:h}
P4_CHANGELIST=${1:-default}
DEPLOYMENT_TARGET=${SYMSLIB_MACOS_DEPLOYMENT_TARGET:-11.0}
MAC_LIB_DIR=${SYMSLIB_ROOT}/lib/Mac
ARCHS=(arm64)

# Runs p4 with tagged output and leaves it in P4_OUTPUT. p4 exits 0 for many per-file errors (e.g. "not on client"), so
# success needs both an "exit: 0" line, which a p4 that failed to start cannot produce, and no "error:" line.
P4_OUTPUT=
p4_checked()
{
	P4_OUTPUT=$(p4 -s "$@" 2>&1) || true
	if ! grep -q '^exit: 0' <<< "${P4_OUTPUT}" || grep -q '^error:' <<< "${P4_OUTPUT}"; then
		print -r -- "${P4_OUTPUT}"
		echo "ERROR: p4 $1 failed."
		exit 1
	fi
}

# Whether the depot has the file, rather than whether it exists locally
is_in_depot()
{
	p4_checked fstat -T headAction "$1"
	grep '^info1: headAction ' <<< "${P4_OUTPUT}" | grep -qv 'delete'
}

# Checks the result of an edit or add by asking Perforce whether the file is now open
check_opened()
{
	p4_checked fstat -T action "$1"
	if ! grep -q '^info1: action ' <<< "${P4_OUTPUT}"; then
		echo "ERROR: $1 is not open in Perforce."
		exit 1
	fi
}

echo "Building SymsLib for macOS ${DEPLOYMENT_TARGET}"

for ARCH in ${ARCHS}; do
	"${ENGINE_ROOT}/Build/BatchFiles/RunUAT.command" BuildCMakeLib \
		-TargetPlatform=Mac \
		-TargetArchitecture=${ARCH} \
		-TargetLib=SymsLib \
		-TargetLibVersion=syms \
		-TargetRootDir="${SYMSLIB_ROOT}" \
		-TargetLibSourcePath="${SYMSLIB_ROOT}" \
		-TargetConfigs=Debug+Release \
		-LibOutputPath=lib \
		-CMakeGenerator=Makefile \
		-CMakeAdditionalArguments="-DCMAKE_OSX_DEPLOYMENT_TARGET=${DEPLOYMENT_TARGET}" \
		-SkipCreateChangelist
done

# BuildCMakeLib writes lib/Mac/<arch>/<Config>/libsyms.a. Merge the architectures into the universal libraries that
# SymsLib.Build.cs links.
for CONFIG SUFFIX in Release '' Debug d; do
	OUTPUT=${MAC_LIB_DIR}/libsyms${SUFFIX}.a
	INPUTS=()
	for ARCH in ${ARCHS}; do
		INPUT=${MAC_LIB_DIR}/${ARCH}/${CONFIG}/libsyms.a
		if [[ ! -f ${INPUT} ]]; then
			echo "ERROR: Expected build output ${INPUT} is missing."
			exit 1
		fi
		INPUTS+=(${INPUT})
	done

	if is_in_depot "${OUTPUT}"; then
		p4_checked edit -c ${P4_CHANGELIST} "${OUTPUT}"
		check_opened "${OUTPUT}"
		lipo -create -output "${OUTPUT}" ${INPUTS}
	else
		lipo -create -output "${OUTPUT}" ${INPUTS}
		p4_checked add -c ${P4_CHANGELIST} "${OUTPUT}"
		check_opened "${OUTPUT}"
	fi

	lipo "${OUTPUT}" -verify_arch ${ARCHS}
	echo "Installed ${OUTPUT} ($(lipo -archs "${OUTPUT}"))"
done

for ARCH in ${ARCHS}; do
	rm -rf "${MAC_LIB_DIR}/${ARCH}"
done

echo
echo "Done. Libraries are opened for edit in changelist ${P4_CHANGELIST}."
