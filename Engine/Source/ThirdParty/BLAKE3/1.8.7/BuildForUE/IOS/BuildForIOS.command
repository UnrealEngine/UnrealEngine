#!/bin/zsh -e
# Copyright Epic Games, Inc. All Rights Reserved.

# Builds lib/IOS/Release (device arm64) and lib/IOS/Simulator (universal arm64 + x86_64).

LIB_ROOT=${0:a:h:h:h}
LIB_NAME=${LIB_ROOT:h:t}
LIB_VERSION=${LIB_ROOT:t}
LIB_FILE=lib${LIB_NAME}.a
LIB_DIR=${LIB_ROOT}/lib/IOS
ENGINE_ROOT=${LIB_ROOT:h:h:h:h}
DEPLOYMENT_TARGET=15.0

# arm64 is the device, iossimulator is the arm64 simulator, x86_64 is the x86_64 simulator.
for Arch in arm64 iossimulator x86_64; do
	echo "Building ${LIB_NAME}-${LIB_VERSION} for iOS ${Arch}..."
	"${ENGINE_ROOT}/Build/BatchFiles/RunUAT.command" BuildCMakeLib -TargetPlatform=IOS -TargetArchitecture=${Arch} -TargetLib=${LIB_NAME} -TargetLibVersion=${LIB_VERSION} -TargetConfigs=Release -LibOutputPath=lib -CMakeGenerator=Makefile -CMakeAdditionalArguments="-DCMAKE_OSX_DEPLOYMENT_TARGET=${DEPLOYMENT_TARGET}" -SkipCreateChangelist
done

mkdir -p "${LIB_DIR}/Release" "${LIB_DIR}/Simulator"
rm -f "${LIB_DIR}/Release/${LIB_FILE}" "${LIB_DIR}/Simulator/${LIB_FILE}"
mv "${LIB_DIR}/arm64/Release/${LIB_FILE}" "${LIB_DIR}/Release/${LIB_FILE}"
lipo -create -output "${LIB_DIR}/Simulator/${LIB_FILE}" "${LIB_DIR}/iossimulator/Release/${LIB_FILE}" "${LIB_DIR}/x86_64/Release/${LIB_FILE}"
rm -rf "${LIB_DIR}/arm64" "${LIB_DIR}/iossimulator" "${LIB_DIR}/x86_64"
