#!/bin/zsh -e
# Copyright Epic Games, Inc. All Rights Reserved.

# Builds lib/Release (device arm64) and lib/Simulator (universal arm64 + x86_64).

LIB_ROOT=${0:a:h:h}
LIB_NAME=${LIB_ROOT:h:t}
LIB_VERSION=${LIB_ROOT:t}
LIB_FILE=lib${LIB_NAME}.a
LIB_DIR=${LIB_ROOT}/lib
ENGINE_ROOT=${LIB_ROOT:h:h:h:h:h:h}
DEPLOYMENT_TARGET=1.0

for Arch in arm64 xrsimulator-arm64 xrsimulator-x86_64; do
	echo "Building ${LIB_NAME}-${LIB_VERSION} for visionOS ${Arch}..."
	"${ENGINE_ROOT}/Build/BatchFiles/RunUAT.command" BuildCMakeLib -TargetPlatform=VisionOS -TargetArchitecture=${Arch} -TargetLib=${LIB_NAME} -TargetLibVersion=${LIB_VERSION} -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="-DCMAKE_OSX_DEPLOYMENT_TARGET=${DEPLOYMENT_TARGET}" -SkipCreateChangelist
done

mkdir -p "${LIB_DIR}/Release" "${LIB_DIR}/Simulator"
rm -f "${LIB_DIR}/Release/${LIB_FILE}" "${LIB_DIR}/Simulator/${LIB_FILE}"
mv "${LIB_DIR}/arm64/Release/${LIB_FILE}" "${LIB_DIR}/Release/${LIB_FILE}"
lipo -create -output "${LIB_DIR}/Simulator/${LIB_FILE}" "${LIB_DIR}/xrsimulator-arm64/Release/${LIB_FILE}" "${LIB_DIR}/xrsimulator-x86_64/Release/${LIB_FILE}"
rm -rf "${LIB_DIR}/arm64" "${LIB_DIR}/xrsimulator-arm64" "${LIB_DIR}/xrsimulator-x86_64"
