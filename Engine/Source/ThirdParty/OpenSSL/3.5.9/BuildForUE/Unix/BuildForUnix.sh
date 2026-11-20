#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Cross-compiles OpenSSL 3.5.9 for Linux from a Windows host, using the UE Linux
# toolchain. Run it from Git Bash (MSYS), with LINUX_MULTIARCH_ROOT set:
#
#   LINUX_MULTIARCH_ROOT='C:\UnrealToolchains\v26_clang-20.1.8-rockylinux8\' ./BuildForUnix.sh [x64|arm64]
#
# The argument picks the architecture and defaults to x64.
#
# Requirements:
#   * Git Bash's perl, which runs Configure and the Makefile's generator scripts.
#     It is missing a few pure-Perl core modules that Configure needs
#     (Locale::Maketext::Simple, ExtUtils::MakeMaker, Pod::Usage); they are taken
#     from Strawberry Perl into a private include directory, so the two Perl
#     installations are never mixed. Strawberry's own perl cannot run this build:
#     it emits Windows paths into a Unix Makefile.
#   * GNU make. Strawberry Perl ships one (gmake.exe).
#   * strings (binutils; Strawberry Perl ships one) and python on PATH, for the
#     checks at the end.
#
# Output, matching what OpenSSL.Build.cs reads:
#   ../../include/Unix/openssl/*.h
#   ../../lib/Unix/<arch>/lib{crypto,ssl}.a
#   ../../lib/Unix/<arch>/UE_OpenSSL.ver
#
# Both architectures share include/Unix. Only the x64 build writes it; the arm64
# build checks that its own headers are the same and fails if they are not.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OPENSSL_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
OPENSSL_VERSION=3.5.9

case "${1:-x64}" in
	x64)   ARCH=x86_64-unknown-linux-gnu;     CONFIGURE_TARGET=linux-x86_64-clang ;;
	arm64) ARCH=aarch64-unknown-linux-gnueabi; CONFIGURE_TARGET=UE-linux-aarch64 ;;
	*)     echo "ERROR: unknown architecture '$1' (expected x64 or arm64)." >&2; exit 1 ;;
esac

STRAWBERRY_PERL_LIB=${STRAWBERRY_PERL_LIB:-/c/Strawberry/perl/lib}
GMAKE=${GMAKE:-/c/Strawberry/c/bin/gmake.exe}
WORK_DIR=${WORK_DIR:-/c/Temp/openssl-${OPENSSL_VERSION}-linux-${ARCH}}

if [ -z "${LINUX_MULTIARCH_ROOT:-}" ]; then
	echo "ERROR: LINUX_MULTIARCH_ROOT is not set." >&2
	exit 1
fi
TOOLCHAIN="$(cygpath -m "${LINUX_MULTIARCH_ROOT}")"
TOOLCHAIN="${TOOLCHAIN%/}/${ARCH}"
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

export PERL5LIB="${WORK_DIR}/perl5"
# The native gmake would otherwise hand PERL5LIB to perl as "C:/...", which perl
# splits at the colon.
export MSYS2_ENV_CONV_EXCL=PERL5LIB
# MSYS rewrites anything that looks like a Unix path when it starts a native
# program. Without this, --openssldir=/ reaches clang as "C:/Program Files/Git/"
# and is baked into libcrypto as OPENSSLDIR - which decides where openssl.cnf,
# and so any providers or engines it names, is loaded from at runtime.
export MSYS2_ARG_CONV_EXCL='*'

cd "${WORK_DIR}/openssl-${OPENSSL_VERSION}"

# OpenSSL's linux-aarch64 target sets RC4_CHAR, which makes RC4_INT an unsigned
# char in configuration.h where x86_64 has an unsigned int. That is the only
# difference between the two architectures' headers, and it changes the layout
# of RC4_KEY, so sharing include/Unix would leave one of them with the wrong
# struct. Build aarch64 without it: RC4 has no assembly there, and the C code
# works with either type. Configure reads every .conf in Configurations.
cat > Configurations/90-ue-linux.conf <<'EOF'
my %targets = (
    "UE-linux-aarch64" => {
        inherit_from => [ "linux-aarch64" ],
        bn_ops       => "SIXTY_FOUR_BIT_LONG",
    },
);
EOF

# Same options as Win64 (see ../Windows/BuildForWindows.bat). --prefix and
# --openssldir match the 1.1.1t Linux build: "/" is root-owned, so the baked-in
# configuration path is not writable by an ordinary user.
/usr/bin/perl ./Configure "${CONFIGURE_TARGET}" \
	no-shared no-tests no-apps no-docs no-module \
	--prefix=/ --openssldir=/ \
	CC="${TOOLCHAIN}/bin/clang.exe" \
	AR="${TOOLCHAIN}/bin/llvm-ar.exe" \
	RANLIB="${TOOLCHAIN}/bin/llvm-ranlib.exe" \
	CFLAGS="--target=${ARCH} --sysroot=${TOOLCHAIN} -O3 -fPIC"

"${GMAKE}" -j"$(nproc)" build_libs SHELL=/usr/bin/sh
"${GMAKE}" install_dev DESTDIR="$(cygpath -m "${WORK_DIR}/stage")" SHELL=/usr/bin/sh

# No -q: grep has to read everything strings writes, or strings can die of
# SIGPIPE and fail the pipeline even though the line was found.
if ! strings libcrypto.a | grep -x 'OPENSSLDIR: "/"' >/dev/null; then
	echo "ERROR: unexpected OPENSSLDIR baked into libcrypto.a:" >&2
	strings libcrypto.a | grep '^OPENSSLDIR' >&2
	exit 1
fi

mkdir -p "${OPENSSL_ROOT}/include/Unix" "${OPENSSL_ROOT}/lib/Unix/${ARCH}"
if [ "${ARCH}" = x86_64-unknown-linux-gnu ]; then
	rm -rf "${OPENSSL_ROOT}/include/Unix/openssl"
	cp -r "${WORK_DIR}/stage/include/openssl" "${OPENSSL_ROOT}/include/Unix/"
elif ! diff -r --strip-trailing-cr "${WORK_DIR}/stage/include/openssl" "${OPENSSL_ROOT}/include/Unix/openssl"; then
	echo "ERROR: the ${ARCH} headers differ from include/Unix, which both architectures share." >&2
	exit 1
fi
# -f: synced archives are read-only until checked out.
cp -f libcrypto.a libssl.a "${OPENSSL_ROOT}/lib/Unix/${ARCH}/"

# Linker version script that keeps UE's OpenSSL symbols from binding to a host
# process' system libcrypto/libssl. Must be regenerated with the archives.
cd "${OPENSSL_ROOT}/.."
python GenerateLinuxVersionScript.py --openssl-version "${OPENSSL_VERSION}"

echo "Done. Remove ${WORK_DIR} when finished."
