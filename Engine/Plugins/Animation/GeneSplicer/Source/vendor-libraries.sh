#!/usr/bin/env bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Copies GeneSplicer and RAF into GeneSplicerLib and their test suites into
# GeneSplicerLibTest, each at the revision pinned below, from local clones of
# the repositories:
#
#   vendor-libraries.sh <repos-root> [<source-dir>]
#   vendor-libraries.sh --verify <repos-root> [<source-dir>]
#
# <repos-root>/<Repo> is a clone holding the pinned revision (fetch first);
# <source-dir> is the plugin's Source directory and defaults to the one this
# script sits in. Every destination directory is deleted and re-extracted, so
# a run is the pinned state exactly, and the plugin descriptor beside
# <source-dir> is given the pinned GeneSplicer's version as its VersionName. --verify
# extracts into a temporary directory instead and compares it and that
# VersionName with <source-dir>, line endings ignored (a Perforce workspace
# may hold text files with CRLF): it lists every file that differs or exists
# on one side only and every entry of the module directories that is neither
# vendored nor one of the modules' own files, and fails if there is any.
#
# Layout: include/<lib> -> GeneSplicerLib/Public/<lib>, src/<lib> ->
# GeneSplicerLib/Private/<lib>, tests/<lib>tests -> GeneSplicerLibTest/Private,
# without each suite's TestRunner.cpp (GeneSplicerLibTestSuite.cpp runs them).
# The libraries both build on are the RigLogic plugin's RigLogicLib.
set -euo pipefail

verify=0
if [ "${1:-}" = "--verify" ]; then
    verify=1
    shift
fi
if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: $0 [--verify] <repos-root> [<source-dir>]" >&2
    exit 2
fi
repos=$1
here=$(cd "$(dirname "$0")" && pwd)
source_dir=${2:-$here}

# RAF is the revision GeneSplicer's cmake pins.
GENESPLICER_REV=v11.1.7
RAF_REV=v6.0.6

vendored="GeneSplicerLib/Public/genesplicer GeneSplicerLib/Private/genesplicer GeneSplicerLibTest/Private/gstests
GeneSplicerLib/Public/raf GeneSplicerLib/Private/raf GeneSplicerLibTest/Private/raftests"

# The module directories the vendored libraries live in, and the entries there that are the modules' own.
areas="GeneSplicerLib/Public GeneSplicerLib/Private GeneSplicerLibTest/Private"
own="GeneSplicerLib/Public/GeneSplicerLib.h GeneSplicerLib/Private/GeneSplicerLib.cpp GeneSplicerLibTest/Private/GeneSplicerLibTest.cpp GeneSplicerLibTest/Private/GeneSplicerLibTestSuite.cpp"

version=$(git -C "$repos/GeneSplicer" show "$GENESPLICER_REV:include/genesplicer/version/Version.h" | sed -n 's/^#define GS_\(MAJOR\|MINOR\|PATCH\)_VERSION \([0-9]*\).*/\2/p' | paste -sd.)
case "$version" in
    [0-9]*.[0-9]*.[0-9]*) ;;
    *) echo "GeneSplicer $GENESPLICER_REV states no version" >&2; exit 1 ;;
esac
version_name="\"VersionName\": \"$version\""
descriptor=$source_dir/../GeneSplicer.uplugin

if [ "$verify" -eq 1 ]; then
    out=$(mktemp -d)
    trap 'rm -rf "$out"' EXIT
else
    out=$source_dir
    for d in $vendored; do
        rm -rf "${out:?}/$d"
    done
fi
lib=$out/GeneSplicerLib
tests=$out/GeneSplicerLibTest/Private

# extract <repo> <rev> <destination-dir> <path-in-repo>
extract() {
    mkdir -p "$3"
    git -C "$repos/$1" archive "$2" "$4" | tar -x -C "$3" --strip-components=1 --exclude=TestRunner.cpp
}

# vendor <repo> <rev> <lib> <tests>
vendor() {
    extract "$1" "$2" "$lib/Public" "include/$3"
    extract "$1" "$2" "$lib/Private" "src/$3"
    extract "$1" "$2" "$tests" "tests/$4"
}

vendor GeneSplicer "$GENESPLICER_REV" genesplicer gstests
vendor RAF "$RAF_REV" raf raftests

# Export patch: RAF is compiled into the GeneSplicerLib binary, so its Defs.h
# reads GeneSplicer's GS_BUILD_SHARED / GS_SHARED pair instead of its own.
sed -i -e 's/\bRAF_BUILD_SHARED\b/GS_BUILD_SHARED/g' -e 's/\bRAF_SHARED\b/GS_SHARED/g' "$lib/Public/raf/Defs.h"

# Engine patch: a change made in the engine tree that the pinned revision does
# not hold. A re-pin drops it once the new revision contains it.
sed -i -e 's/^    void SetUp() {$/    void SetUp() override {/' "$tests/gstests/types/TestVariableWidthMatrix.cpp"

if [ "$verify" -eq 1 ]; then
    differences=$(for d in $vendored; do
        diff -rq --strip-trailing-cr "$out/$d" "$source_dir/$d" 2>&1 || true
    done
    for area in $areas; do
        for entry in "$source_dir/$area"/*; do
            case " $(echo $vendored) $own " in
                *" $area/$(basename "$entry") "*) ;;
                *) echo "$source_dir/$area/$(basename "$entry") is neither vendored nor one of the modules' own files" ;;
            esac
        done
    done
    grep -q -F "$version_name" "$descriptor" 2>&1 || echo "$descriptor does not hold $version_name")
    if [ -n "$differences" ]; then
        echo "$differences" | sed -e "s#$out/#pinned: #g" -e "s#$source_dir/#tree: #g"
        echo "$source_dir differs from the pinned state" >&2
        exit 1
    fi
    echo "$source_dir is the pinned state"
    exit 0
fi

# -b: the descriptor keeps its line endings.
sed -i -b -e "s/\"VersionName\": \"[^\"]*\"/$version_name/" "$descriptor"

echo "vendored into $source_dir: GeneSplicer $GENESPLICER_REV, RAF $RAF_REV -> GeneSplicerLib, GeneSplicerLibTest"
