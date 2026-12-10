#!/bin/zsh -e
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# The shared CMake/PlatformScripts/Mac/BuildLibForMac.command helper assumes
# the library lives under Engine/Source/ThirdParty, so this script drives
# BuildCMakeLib directly (Pippen lives under Engine/Plugins/Runtime) and then
# merges the per-arch outputs into a universal binary, same as the helper.

SDK_ROOT=${0:a:h:h:h}
ENGINE_ROOT=${0:a:h:h:h:h:h:h:h}

ARCHS=(arm64 x86_64)
CONFIG=Release
LIB_DIR=${SDK_ROOT}/lib/Mac

for Arch in ${ARCHS}; do
	"${ENGINE_ROOT}/Build/BatchFiles/RunUAT.command" BuildCMakeLib -TargetPlatform=Mac -TargetArchitecture=${Arch} -TargetLib=Pippen -TargetLibVersion=Sdk "-TargetRootDir=${SDK_ROOT}" -TargetConfigs=${CONFIG} -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="-DCMAKE_OSX_DEPLOYMENT_TARGET=11.0" -SkipCreateChangelist
done

# Merge the per-arch outputs into universal binaries. Every per-arch output
# directory must exist and the merge must actually produce something before
# the per-arch trees are removed; otherwise fail loudly rather than exiting 0
# with no ${LIB_DIR}/${CONFIG} output for Pippen.Build.cs to link against.
for Arch in ${ARCHS}; do
	if [ ! -d ${LIB_DIR}/${Arch}/${CONFIG} ]; then
		echo "error: ${LIB_DIR}/${Arch}/${CONFIG} does not exist; BuildCMakeLib produced no ${Arch} output" >&2
		exit 1
	fi
done

Archives=(${LIB_DIR}/${ARCHS[-1]}/${CONFIG}/*(N))
if [ ${#Archives} -eq 0 ]; then
	echo "error: no archives found in ${LIB_DIR}/${ARCHS[-1]}/${CONFIG}; nothing to merge" >&2
	exit 1
fi

mkdir -p ${LIB_DIR}/${CONFIG}
for Archive in ${Archives}; do
	Filename=${Archive:t}
	echo "Creating universal ${Filename}..."
	lipo -create -output ${LIB_DIR}/${CONFIG}/${Filename} ${LIB_DIR}/${^ARCHS}/${CONFIG}/${Filename}
	if [ ! -f ${LIB_DIR}/${CONFIG}/${Filename} ]; then
		echo "error: lipo did not produce ${LIB_DIR}/${CONFIG}/${Filename}" >&2
		exit 1
	fi
done

# Every archive has been merged; the per-arch trees are no longer needed.
rm -rf ${LIB_DIR}/${^ARCHS}
