#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Cross-compiles OpenSSL 3.5.9 for Android from a Windows host, using the NDK.
# Run it from Git Bash (MSYS), with NDKROOT pointing at the NDK the engine
# builds with (see Engine/Config/Android/Android_SDK.json):
#
#   NDKROOT='C:\Android\Sdk\ndk\27.2.12479018' ./BuildForAndroid.sh [arm64|x64]
#
# The argument picks the architecture and defaults to arm64. Build arm64 first:
# see the note on headers below.
#
# Requirements: the same as ../Unix/BuildForUnix.sh, which explains them - Git
# Bash's perl with three modules borrowed from Strawberry Perl, GNU make, and
# strings on PATH.
#
# Output, matching what OpenSSL.Build.cs reads:
#   ../../include/Android/openssl/*.h
#   ../../lib/Android/<ARM64|x64>/lib{crypto,ssl}.a
#
# Both architectures share include/Android. Only the arm64 build writes it; the
# x64 build checks that its own headers are the same and fails if they are not.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OPENSSL_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
OPENSSL_VERSION=3.5.9
# The API level UE's Android toolchain file defaults to
# (Engine/Source/ThirdParty/CMake/PlatformScripts/Android/Android.cmake).
ANDROID_API=${ANDROID_API:-26}

case "${1:-arm64}" in
	arm64) UE_ARCH=ARM64; TRIPLE=aarch64-linux-android; CONFIGURE_TARGET=UE-android-arm64 ;;
	x64)   UE_ARCH=x64;   TRIPLE=x86_64-linux-android;  CONFIGURE_TARGET=UE-android-x86_64 ;;
	*)     echo "ERROR: unknown architecture '$1' (expected arm64 or x64)." >&2; exit 1 ;;
esac

STRAWBERRY_PERL_LIB=${STRAWBERRY_PERL_LIB:-/c/Strawberry/perl/lib}
GMAKE=${GMAKE:-/c/Strawberry/c/bin/gmake.exe}
WORK_DIR=${WORK_DIR:-/c/Temp/openssl-${OPENSSL_VERSION}-android-${UE_ARCH}}

if [ -z "${NDKROOT:-}" ]; then
	echo "ERROR: NDKROOT is not set." >&2
	exit 1
fi
# OpenSSL's Makefile runs the compiler path unquoted.
case "${NDKROOT}" in
	*" "*) echo "ERROR: NDKROOT contains a space, which OpenSSL's Makefile cannot handle: ${NDKROOT}" >&2; exit 1 ;;
esac
TOOLCHAIN="$(cygpath -m "${NDKROOT}")"
TOOLCHAIN="${TOOLCHAIN%/}/toolchains/llvm/prebuilt/windows-x86_64"
for f in "${GMAKE}" "${STRAWBERRY_PERL_LIB}/Locale/Maketext/Simple.pm" "${TOOLCHAIN}/bin/clang.exe"; do
	[ -e "$f" ] || { echo "ERROR: missing $f" >&2; exit 1; }
done

# Never build inside the depot tree: extract to a scratch directory.
rm -rf "${WORK_DIR}"
mkdir -p "${WORK_DIR}/perl5"
tar -xzf "${OPENSSL_ROOT}/openssl-${OPENSSL_VERSION}.tar.gz" -C "${WORK_DIR}"
mkdir -p "${WORK_DIR}/perl5/Locale/Maketext"
cp "${STRAWBERRY_PERL_LIB}/Locale/Maketext/Simple.pm" "${WORK_DIR}/perl5/Locale/Maketext/"
cp -r "${STRAWBERRY_PERL_LIB}/ExtUtils" "${STRAWBERRY_PERL_LIB}/Pod" "${WORK_DIR}/perl5/"

# See ../Unix/BuildForUnix.sh for what these three guard against.
export PERL5LIB="${WORK_DIR}/perl5"
export MSYS2_ENV_CONV_EXCL=PERL5LIB
export MSYS2_ARG_CONV_EXCL='*'

cd "${WORK_DIR}/openssl-${OPENSSL_VERSION}"

# OpenSSL's own android-* targets are not used, for two reasons.
#
# They locate the NDK themselves and settle on its <triple><api>-clang wrapper
# scripts, which on a Windows host are .cmd files that the Makefile's shell
# cannot run. These targets take the compiler from the command line instead;
# clang finds the NDK sysroot on its own, relative to where it is installed.
#
# And android-arm64 sets RC4_CHAR, which makes RC4_INT an unsigned char in
# configuration.h where x86_64 has an unsigned int. That is the only difference
# between the two architectures' headers, and it changes the layout of RC4_KEY,
# so sharing include/Android would leave one of them with the wrong struct. RC4
# has no assembly on aarch64, and the C code works with either type.
#
# Everything else is what 15-android.conf sets. Configure reads every .conf in
# Configurations.
cat > Configurations/90-ue-android.conf <<'EOF'
my %targets = (
    "UE-android" => {
        inherit_from     => [ "linux-generic32" ],
        template         => 1,
        bn_ops           => "SIXTY_FOUR_BIT_LONG",
        bin_cflags       => "-fPIE",
        bin_lflags       => "-pie",
        enable           => [ ],
    },
    "UE-android-arm64" => {
        inherit_from     => [ "UE-android" ],
        asm_arch         => 'aarch64',
        perlasm_scheme   => "linux64",
    },
    "UE-android-x86_64" => {
        inherit_from     => [ "UE-android" ],
        asm_arch         => 'x86_64',
        perlasm_scheme   => "elf",
    },
);
EOF

# Same options as the other platforms' 3.x builds (see
# ../Windows/BuildForWindows.bat), and the --prefix and --openssldir of the
# 1.1.1t Android build: "/" is not writable by an application, so nothing it
# can create is picked up as OpenSSL's configuration file.
/usr/bin/perl ./Configure "${CONFIGURE_TARGET}" \
	no-shared no-tests no-apps no-docs no-module \
	--prefix=/ --openssldir=/ \
	CC="${TOOLCHAIN}/bin/clang.exe" \
	AR="${TOOLCHAIN}/bin/llvm-ar.exe" \
	RANLIB="${TOOLCHAIN}/bin/llvm-ranlib.exe" \
	CFLAGS="--target=${TRIPLE}${ANDROID_API} -O3 -fPIC"

"${GMAKE}" -j"$(nproc)" build_libs SHELL=/usr/bin/sh
"${GMAKE}" install_dev DESTDIR="$(cygpath -m "${WORK_DIR}/stage")" SHELL=/usr/bin/sh

# No -q: grep has to read everything strings writes, or strings can die of
# SIGPIPE and fail the pipeline even though the line was found.
if ! strings libcrypto.a | grep -x 'OPENSSLDIR: "/"' >/dev/null; then
	echo "ERROR: unexpected OPENSSLDIR baked into libcrypto.a:" >&2
	strings libcrypto.a | grep '^OPENSSLDIR' >&2
	exit 1
fi

mkdir -p "${OPENSSL_ROOT}/include/Android" "${OPENSSL_ROOT}/lib/Android/${UE_ARCH}"
if [ "${UE_ARCH}" = ARM64 ]; then
	rm -rf "${OPENSSL_ROOT}/include/Android/openssl"
	cp -r "${WORK_DIR}/stage/include/openssl" "${OPENSSL_ROOT}/include/Android/"
elif ! diff -r --strip-trailing-cr "${WORK_DIR}/stage/include/openssl" "${OPENSSL_ROOT}/include/Android/openssl"; then
	echo "ERROR: the ${UE_ARCH} headers differ from include/Android, which both architectures share." >&2
	exit 1
fi
# -f: synced archives are read-only until checked out.
cp -f libcrypto.a libssl.a "${OPENSSL_ROOT}/lib/Android/${UE_ARCH}/"

echo "Done. Remove ${WORK_DIR} when finished."
