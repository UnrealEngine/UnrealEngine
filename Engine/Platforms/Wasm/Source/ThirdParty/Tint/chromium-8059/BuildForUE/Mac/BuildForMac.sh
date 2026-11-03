#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.

# Builds the shader format's Tint for Mac arm64 with BuildCMakeLib, the recipe Build/BuildDawn.ps1 uses for Win64:
#   tint     = Dawn chromium/8059 (42d0e90fe355) + Build/ThirdPartySource/dawn-tint-0001, 0002
#   tint-sm5 = the same + dawn-tint-0003 (--allow-non-uniform-subgroups, the desktop tier's Tint)
# Output: bin/Mac/arm64/Release/{tint,tint-sm5}. The Dawn checkout goes to src/ and is not checked in.

set -e

TARGET=Tint
VERSION=chromium-8059
DAWN_BASE=42d0e90fe355
ARCH=arm64

LIB_ROOT=$(realpath "${0%/*}/../..")
ENGINE_ROOT=$(realpath "${0%/*}/../../../../../../../..")
PATCHES=${ENGINE_ROOT}/Platforms/Wasm/Build/ThirdPartySource
SRC=${LIB_ROOT}/src
BIN=${LIB_ROOT}/bin/Mac/${ARCH}/Release

# The Command Line Tools SDK can be broken on new macOS releases; build with the engine's Xcode toolchain and SDK
export DEVELOPER_DIR=${DEVELOPER_DIR:-$(xcode-select -p)}
export CC="$(xcrun -f clang)" CXX="$(xcrun -f clang++)" SDKROOT="$(xcrun --sdk macosx --show-sdk-path)"

if [ ! -d "${SRC}/.git" ]; then
	git clone --depth 1 --branch chromium/8059 https://dawn.googlesource.com/dawn "${SRC}"
fi
if ! git -C "${SRC}" merge-base --is-ancestor ${DAWN_BASE} HEAD; then
	echo "${SRC} is not chromium/8059 (${DAWN_BASE}) or a patch on it"; exit 1
fi
PATCH_COUNT() { git -C "${SRC}" rev-list --count ${DAWN_BASE}..HEAD; }
GIT_AM=(git -C "${SRC}" -c user.name=ue-build -c user.email=ue-build@localhost am)

# BuildDawn.ps1's Configure flags, Tint only; the prefix map keeps machine paths out of __FILE__ (Tint's ICE messages quote it)
CMAKE_ADDITIONAL_ARGUMENTS="-DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DCMAKE_OSX_SYSROOT=${SDKROOT} -DCMAKE_C_COMPILER=${CC} -DCMAKE_CXX_COMPILER=${CXX} -DDAWN_FETCH_DEPENDENCIES=ON -DDAWN_ENABLE_METAL=OFF -DDAWN_ENABLE_VULKAN=OFF -DDAWN_ENABLE_OPENGLES=OFF -DDAWN_ENABLE_DESKTOP_GL=OFF -DDAWN_ENABLE_NULL=ON -DTINT_BUILD_SPV_READER=ON -DTINT_BUILD_WGSL_WRITER=ON -DTINT_BUILD_CMD_TOOLS=ON -DDAWN_BUILD_SAMPLES=OFF -DTINT_BUILD_TESTS=OFF -DDAWN_BUILD_TESTS=OFF -DDAWN_BUILD_PROTOBUF=OFF -DCMAKE_C_FLAGS_INIT=-ffile-prefix-map=${SRC}/= -DCMAKE_CXX_FLAGS_INIT=-ffile-prefix-map=${SRC}/="

build_tint() {
	bash "${ENGINE_ROOT}/Build/BatchFiles/RunUAT.sh" BuildCMakeLib -TargetPlatform=Mac -TargetArchitecture=${ARCH} -TargetLib=${TARGET} -TargetLibVersion=${VERSION} -TargetRootDir="${LIB_ROOT}" -TargetLibSourcePath="${SRC}" -TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -CMakeGenerator=Makefile -MakeTarget=tint_cmd_tint_cmd -CMakeAdditionalArguments="${CMAKE_ADDITIONAL_ARGUMENTS}" -SkipCreateChangelist
}

# tint: patches 1-2
if [ "$(PATCH_COUNT)" = "0" ]; then
	"${GIT_AM[@]}" "${PATCHES}"/dawn-tint-0001-*.patch "${PATCHES}"/dawn-tint-0002-*.patch
fi
if [ "$(PATCH_COUNT)" != "2" ]; then
	echo "${SRC} has $(PATCH_COUNT) commits over ${DAWN_BASE}; tint needs exactly patches 0001-0002 (remove src/ to start over)"; exit 1
fi
build_tint
mv "${BIN}/tint" "${BIN}/tint.patches-1-2"

# tint-sm5: + patch 3 (the build writes tint again)
"${GIT_AM[@]}" "${PATCHES}"/dawn-tint-0003-*.patch
build_tint
mv "${BIN}/tint" "${BIN}/tint-sm5"
mv "${BIN}/tint.patches-1-2" "${BIN}/tint"

# Only the two executables are kept; Dawn's static libraries and the build tree are intermediates
rm -rf "${LIB_ROOT}/lib" "${LIB_ROOT}/Intermediate"
file "${BIN}/tint" "${BIN}/tint-sm5"
