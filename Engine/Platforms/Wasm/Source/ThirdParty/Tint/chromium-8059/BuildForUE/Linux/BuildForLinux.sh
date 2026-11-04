#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.

# Builds the shader format's Tint for Linux x86_64, the recipe Build/BuildDawn.ps1 uses for Win64 and BuildForMac.sh for Mac:
#   tint     = Dawn chromium/8059 (42d0e90fe355) + Build/ThirdPartySource/dawn-tint-0001, 0002, 0004-0018,
#              with dawn-spirv-tools-0001 on third_party/spirv-tools/src
#   tint-sm5 = the same + dawn-tint-0003 (--allow-non-uniform-subgroups, the desktop tier's Tint)
# Output: bin/Linux/x86_64/Release/{tint,tint-sm5}. The Dawn checkout goes to src/ and is not checked in.
# Release, no debug info, stripped. Dynamically linked against glibc 2.28 and libstdc++ 6.0.25 (Rocky/Alma Linux 8, the
# engine's Linux toolchain baseline), with the newer libstdc++ parts linked in from gcc-toolset's libstdc++_nonshared.a, so
# the executables run on any x86_64 Linux the editor runs on. They must stay dynamic: UBA reaches a child process through the
# dynamic loader (LD_PRELOAD), and a stripped static executable would run outside its file virtualisation, so a shader
# compile under UBA could not read the SPIR-V the shader format wrote for it.
# Needs git, cmake, ninja, python3 and readelf, and either
#   - an EL8 system with a gcc-toolset (for example the manylinux_2_28 image), building with its gcc, or
#   - SYSROOT=<root of such a system>: clang and lld from the build host, compiling and linking against that root.

set -euo pipefail

DAWN_BASE=42d0e90fe355
ARCH=x86_64

LIB_ROOT=$(realpath "${0%/*}/../..")
ENGINE_ROOT=$(realpath "${0%/*}/../../../../../../../..")
PATCHES=${PATCHES:-${ENGINE_ROOT}/Platforms/Wasm/Build/ThirdPartySource}
SRC=${LIB_ROOT}/src
BUILD=${LIB_ROOT}/Intermediate/Linux/${ARCH}/Release
BIN=${LIB_ROOT}/bin/Linux/${ARCH}/Release
JOBS=${JOBS:-$(nproc)}

TOOLCHAIN_FLAGS=""
LINK_FLAGS=""
if [ -n "${SYSROOT:-}" ]; then
	SYSROOT=$(realpath "${SYSROOT}")
	GCC_DIR=$(ls -d "${SYSROOT}"/opt/rh/gcc-toolset-*/root/usr/lib/gcc/x86_64-redhat-linux/* | sort -V | tail -1)
	export CC="${CC:-$(command -v clang)}" CXX="${CXX:-$(command -v clang++)}"
	TOOLCHAIN_FLAGS="--sysroot=${SYSROOT} --gcc-install-dir=${GCC_DIR}"
	LINK_FLAGS="-fuse-ld=lld"
else
	export CC="${CC:-$(command -v gcc)}" CXX="${CXX:-$(command -v g++)}"
fi

if [ ! -d "${SRC}/.git" ]; then
	git init -q "${SRC}"
	git -C "${SRC}" remote add origin https://dawn.googlesource.com/dawn
	git -C "${SRC}" fetch -q --filter=blob:none origin chromium/8059
	git -C "${SRC}" checkout -q "$(git -C "${SRC}" rev-parse --verify "${DAWN_BASE}^{commit}")"
fi
if ! git -C "${SRC}" merge-base --is-ancestor ${DAWN_BASE} HEAD; then
	echo "${SRC} is not chromium/8059 (${DAWN_BASE}) or a patch on it"; exit 1
fi
PATCH_COUNT() { git -C "${SRC}" rev-list --count ${DAWN_BASE}..HEAD; }
GIT_AM=(git -C "${SRC}" -c user.name=ue-build -c user.email=ue-build@localhost am -q)
SPVT=${SRC}/third_party/spirv-tools/src
SPVT_PATCH="opt: DefUseManager builds its user entries on first use"

# Fetch the dependencies here rather than at configure (DAWN_FETCH_DEPENDENCIES=ON checks out the DEPS revision of any
# dependency whose HEAD differs, which would revert the spirv-tools patch), then patch spirv-tools
python3 "${SRC}/tools/fetch_dawn_dependencies.py" --directory "${SRC}"
if [ "$(git -C "${SPVT}" log -1 --format=%s)" != "${SPVT_PATCH}" ]; then
	git -C "${SPVT}" -c user.name=ue-build -c user.email=ue-build@localhost am -q "${PATCHES}"/dawn-spirv-tools-0001-*.patch
fi

# BuildDawn.ps1's Configure flags, Tint only; the prefix map keeps machine paths out of __FILE__ (Tint's ICE messages quote it)
MAP="-ffile-prefix-map=${SRC}/="
configure_tint() {
	cmake -S "${SRC}" -B "${BUILD}" -G Ninja -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_C_COMPILER="${CC}" -DCMAKE_CXX_COMPILER="${CXX}" \
		-DCMAKE_C_FLAGS_INIT="${MAP} ${TOOLCHAIN_FLAGS}" -DCMAKE_CXX_FLAGS_INIT="${MAP} ${TOOLCHAIN_FLAGS}" \
		-DCMAKE_EXE_LINKER_FLAGS_INIT="${TOOLCHAIN_FLAGS} ${LINK_FLAGS}" \
		-DDAWN_FETCH_DEPENDENCIES=OFF -DDAWN_BUILD_PROTOBUF=OFF \
		-DDAWN_ENABLE_VULKAN=OFF -DDAWN_ENABLE_OPENGLES=OFF -DDAWN_ENABLE_DESKTOP_GL=OFF -DDAWN_ENABLE_NULL=ON \
		-DDAWN_USE_X11=OFF -DDAWN_USE_WAYLAND=OFF -DDAWN_USE_GLFW=OFF \
		-DTINT_BUILD_SPV_READER=ON -DTINT_BUILD_WGSL_WRITER=ON -DTINT_BUILD_CMD_TOOLS=ON \
		-DDAWN_BUILD_SAMPLES=OFF -DTINT_BUILD_TESTS=OFF -DDAWN_BUILD_TESTS=OFF
}
build_tint() {
	[ "$(git -C "${SPVT}" log -1 --format=%s)" = "${SPVT_PATCH}" ] || { echo "${SPVT} lost dawn-spirv-tools-0001"; exit 1; }
	cmake --build "${BUILD}" -j "${JOBS}" --target tint_cmd_tint_cmd
	[ "$(git -C "${SPVT}" log -1 --format=%s)" = "${SPVT_PATCH}" ] || { echo "${SPVT} lost dawn-spirv-tools-0001"; exit 1; }
}

mkdir -p "${BIN}"

# tint: patches 1-2, 4-18
if [ "$(PATCH_COUNT)" = "0" ]; then
	"${GIT_AM[@]}" "${PATCHES}"/dawn-tint-0001-*.patch "${PATCHES}"/dawn-tint-0002-*.patch "${PATCHES}"/dawn-tint-00{04,05,06,07,08,09,10,11,12,13,14,15,16,17,18}-*.patch
fi
if [ "$(PATCH_COUNT)" != "17" ]; then
	echo "${SRC} has $(PATCH_COUNT) commits over ${DAWN_BASE}; tint needs exactly patches 0001-0002 and 0004-0018 (remove src/ to start over)"; exit 1
fi
configure_tint
build_tint
cp "${BUILD}/tint" "${BIN}/tint"

# tint-sm5: + patch 3, which touches only the tint command's options and applies on top of 4-18 (the build writes tint again)
"${GIT_AM[@]}" "${PATCHES}"/dawn-tint-0003-*.patch
build_tint
cp "${BUILD}/tint" "${BIN}/tint-sm5"

strip --strip-all "${BIN}/tint" "${BIN}/tint-sm5"
chmod 755 "${BIN}/tint" "${BIN}/tint-sm5"

# Only the two executables are kept; the build tree is an intermediate
rm -rf "${LIB_ROOT}/Intermediate"

# tint-sm5 alone has patch 3's option; both are dynamic, need nothing newer than EL8's glibc 2.28 and libstdc++ 6.0.25, and
# keep no symbol table
grep -q -a non-uniform-subgroups "${BIN}/tint-sm5"
if grep -q -a non-uniform-subgroups "${BIN}/tint"; then echo "tint has patch 3" >&2; exit 1; fi
for EXE in "${BIN}/tint" "${BIN}/tint-sm5"; do
	readelf -l "${EXE}" | grep -q "Requesting program interpreter" || { echo "${EXE} is not dynamically linked" >&2; exit 1; }
	NEWEST=$(readelf -V "${EXE}" | grep -o -E "(GLIBC|GLIBCXX|CXXABI)_[0-9.]+" | sort -u | sort -t_ -k1,1 -k2,2V | \
		awk -F_ '{v[$1]=$2} END {for (k in v) print k "_" v[k]}')
	echo "${EXE##*/} needs: $(readelf -d "${EXE}" | grep NEEDED | sed -E 's/.*\[(.*)\]/\1/' | tr '\n' ' '); newest: ${NEWEST//$'\n'/ }"
	for LIMIT in GLIBC_2.28 GLIBCXX_3.4.25 CXXABI_1.3.11; do
		HAVE=$(echo "${NEWEST}" | grep "^${LIMIT%%_*}_" || true)
		if [ -n "${HAVE}" ] && [ "$(printf '%s\n%s\n' "${HAVE#*_}" "${LIMIT#*_}" | sort -V | tail -1)" != "${LIMIT#*_}" ]; then
			echo "${EXE} needs ${HAVE}, newer than ${LIMIT}" >&2; exit 1
		fi
	done
done
