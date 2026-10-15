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
PINNED_VERSION="2.3.9"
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
SHA_MAC_ARM64="177d6d978cb7fef0e5f7e7f7cbafbfb93e540c92c40d619ddac85cbc33b2c6b6"
SHA_MAC_X64="65ae29e5626d48ffde7a2f93aa50524f86cbd53aabad78ae36bbc6c4e8e4aca2"
SHA_LINUX="7c8de6b07be9e3260a947fe428f3b19ef200d8c939c3c9d9e1462f028281de74"
SHA_WIN64="6a7a1fb7e71e7bb55d85e3548fc1e2126440e488290acb0fb3c66f7307d48f91"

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
