#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Refreshes the vendored mozilla/dump_syms prebuilt binaries under
# Engine/Binaries/ThirdParty/DumpSyms.
# Run from a Mac (needs `lipo` to build the macOS universal binary). Requires curl/tar/unzip/shasum.
#
# Usage: ./update_dump_syms.sh [version]   (default version below)
#
# Each downloaded binary is verified against the pinned SHA256 values below before it is
# installed. The pins are specific to PINNED_VERSION; bumping the version requires updating them
# (rerun, read the "expected"/"got" mismatch it prints, and paste the new hashes here).

set -euo pipefail
PINNED_VERSION="2.3.7"
VERSION="${1:-$PINNED_VERSION}"
BASE="https://github.com/mozilla/dump_syms/releases/download/v${VERSION}"
HERE="$(cd "$(dirname "$0")" && pwd)"
# This script lives under Engine/Source/ThirdParty/DumpSyms; the binaries it refreshes live under
# Engine/Binaries/ThirdParty/DumpSyms.
DEST="$HERE/../../../Binaries/ThirdParty/DumpSyms"
mkdir -p "$DEST"                 # create before cd; otherwise 'cd' fails under 'set -e' on a fresh tree
DEST="$(cd "$DEST" && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# SHA256 of the extracted binary inside each release asset (pinned to PINNED_VERSION).
SHA_MAC_ARM64="c8cc690d398829dc008bdf6a3a38c235177b52a8610e9588b9c7cf8d0764161a"
SHA_MAC_X64="bacd3d4e0c49553b9ffc11cac4ac1970a8ef21670d5c60c4a912bbb91df35a87"
SHA_LINUX="8110aff6c8f4a4158874cc5095243fda35a9eb81c98bd7a3c4c6ae499eee2531"
SHA_WIN64="cfecdecca47b8a2c111aafec04980323ae6f757c6d48b70dc1142b14bdd45abc"

if [ "$VERSION" != "$PINNED_VERSION" ]; then
  echo "ERROR: requested v${VERSION} but checksums are pinned to v${PINNED_VERSION}." >&2
  echo "       Update PINNED_VERSION and the SHA_* values, then rerun." >&2
  exit 1
fi

verify() { # <file> <expected-sha256>
  local got; got="$(shasum -a 256 "$1" | awk '{print $1}')"
  if [ "$got" != "$2" ]; then
    echo "ERROR: checksum mismatch for $1" >&2
    echo "       expected $2" >&2
    echo "       got      $got" >&2
    exit 1
  fi
}

echo "Fetching mozilla/dump_syms v${VERSION}..."
curl -fsSL -o "$TMP/mac-arm64.tar.xz" "$BASE/dump_syms-aarch64-apple-darwin.tar.xz"
curl -fsSL -o "$TMP/mac-x64.tar.xz"   "$BASE/dump_syms-x86_64-apple-darwin.tar.xz"
curl -fsSL -o "$TMP/linux.tar.xz"     "$BASE/dump_syms-x86_64-unknown-linux-gnu.tar.xz"
curl -fsSL -o "$TMP/win.zip"          "$BASE/dump_syms-x86_64-pc-windows-msvc.zip"

( cd "$TMP" && tar xf mac-arm64.tar.xz && tar xf mac-x64.tar.xz && tar xf linux.tar.xz && unzip -oq win.zip -d win )

# Verify the extracted upstream binaries before installing any of them.
verify "$TMP/dump_syms-aarch64-apple-darwin/dump_syms"   "$SHA_MAC_ARM64"
verify "$TMP/dump_syms-x86_64-apple-darwin/dump_syms"    "$SHA_MAC_X64"
verify "$TMP/dump_syms-x86_64-unknown-linux-gnu/dump_syms" "$SHA_LINUX"
verify "$TMP/win/dump_syms.exe"                          "$SHA_WIN64"

mkdir -p "$DEST/Mac" "$DEST/Linux" "$DEST/Win64"

# macOS: universal (arm64 + x86_64)
lipo -create \
  "$TMP/dump_syms-aarch64-apple-darwin/dump_syms" \
  "$TMP/dump_syms-x86_64-apple-darwin/dump_syms" \
  -output "$DEST/Mac/dump_syms"
cp "$TMP/dump_syms-x86_64-unknown-linux-gnu/dump_syms" "$DEST/Linux/dump_syms"
cp "$TMP/win/dump_syms.exe" "$DEST/Win64/dump_syms.exe"
chmod +x "$DEST/Mac/dump_syms" "$DEST/Linux/dump_syms" "$DEST/Win64/dump_syms.exe"

echo "Done. Pinned version: ${VERSION}"
echo "Remember to 'p4 edit -t binary+x' the three binaries before running this, then submit."
