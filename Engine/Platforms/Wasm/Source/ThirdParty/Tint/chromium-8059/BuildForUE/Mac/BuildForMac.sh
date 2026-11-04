#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.

# Builds the shader format's Tint for Mac arm64 with BuildCMakeLib, the recipe Build/BuildDawn.ps1 uses for Win64:
#   tint     = Dawn chromium/8059 (42d0e90fe355) + Build/ThirdPartySource/dawn-tint-0001, 0002, 0004-0018,
#              with dawn-spirv-tools-0001 on third_party/spirv-tools/src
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
SPVT=${SRC}/third_party/spirv-tools/src
SPVT_PATCH="opt: DefUseManager builds its user entries on first use"

# Fetch the dependencies here rather than at configure (DAWN_FETCH_DEPENDENCIES=ON checks out the DEPS revision of any
# dependency whose HEAD differs, which would revert the spirv-tools patch), then patch spirv-tools
python3 "${SRC}/tools/fetch_dawn_dependencies.py" --directory "${SRC}"
if [ "$(git -C "${SPVT}" log -1 --format=%s)" != "${SPVT_PATCH}" ]; then
	git -C "${SPVT}" -c user.name=ue-build -c user.email=ue-build@localhost am "${PATCHES}"/dawn-spirv-tools-0001-*.patch
fi

# BuildDawn.ps1's Configure flags, Tint only; TintBuild.cmake adds the prefix map and the tint output path
CMAKE_ADDITIONAL_ARGUMENTS="-DCMAKE_PROJECT_INCLUDE=${LIB_ROOT}/BuildForUE/Mac/TintBuild.cmake -DUE_TINT_BIN=${BIN} -DUE_PREFIX_MAP=${SRC} -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DCMAKE_OSX_SYSROOT=${SDKROOT} -DCMAKE_C_COMPILER=${CC} -DCMAKE_CXX_COMPILER=${CXX} -DDAWN_FETCH_DEPENDENCIES=OFF -DDAWN_ENABLE_METAL=OFF -DDAWN_ENABLE_VULKAN=OFF -DDAWN_ENABLE_OPENGLES=OFF -DDAWN_ENABLE_DESKTOP_GL=OFF -DDAWN_ENABLE_NULL=ON -DTINT_BUILD_SPV_READER=ON -DTINT_BUILD_WGSL_WRITER=ON -DTINT_BUILD_CMD_TOOLS=ON -DDAWN_BUILD_SAMPLES=OFF -DTINT_BUILD_TESTS=OFF -DDAWN_BUILD_TESTS=OFF -DDAWN_BUILD_PROTOBUF=OFF"

build_tint() {
	[ "$(git -C "${SPVT}" log -1 --format=%s)" = "${SPVT_PATCH}" ] || { echo "${SPVT} lost dawn-spirv-tools-0001"; exit 1; }
	bash "${ENGINE_ROOT}/Build/BatchFiles/RunUAT.sh" BuildCMakeLib -TargetPlatform=Mac -TargetArchitecture=${ARCH} -TargetLib=${TARGET} -TargetLibVersion=${VERSION} -TargetRootDir="${LIB_ROOT}" -TargetLibSourcePath="${SRC}" -TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -CMakeGenerator=Makefile -MakeTarget=tint_cmd_tint_cmd -CMakeAdditionalArguments="${CMAKE_ADDITIONAL_ARGUMENTS}" -SkipCreateChangelist
	[ "$(git -C "${SPVT}" log -1 --format=%s)" = "${SPVT_PATCH}" ] || { echo "${SPVT} lost dawn-spirv-tools-0001"; exit 1; }
}

# tint: patches 1-2, 4-18
if [ "$(PATCH_COUNT)" = "0" ]; then
	"${GIT_AM[@]}" "${PATCHES}"/dawn-tint-0001-*.patch "${PATCHES}"/dawn-tint-0002-*.patch "${PATCHES}"/dawn-tint-00{04,05,06,07,08,09,10,11,12,13,14,15,16,17,18}-*.patch
fi
if [ "$(PATCH_COUNT)" != "17" ]; then
	echo "${SRC} has $(PATCH_COUNT) commits over ${DAWN_BASE}; tint needs exactly patches 0001-0002 and 0004-0018 (remove src/ to start over)"; exit 1
fi
build_tint
mv "${BIN}/tint" "${BIN}/tint.without-patch-3"

# tint-sm5: + patch 3, which touches only the tint command's options and applies on top of 4-18 (the build writes tint again)
"${GIT_AM[@]}" "${PATCHES}"/dawn-tint-0003-*.patch
build_tint
mv "${BIN}/tint" "${BIN}/tint-sm5"
mv "${BIN}/tint.without-patch-3" "${BIN}/tint"

# Only the two executables are kept; Dawn's static libraries and the build tree are intermediates
rm -rf "${LIB_ROOT}/lib" "${LIB_ROOT}/Intermediate"
file "${BIN}/tint" "${BIN}/tint-sm5"
