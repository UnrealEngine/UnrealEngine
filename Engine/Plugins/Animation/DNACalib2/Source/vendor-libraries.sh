#!/usr/bin/env bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Copies DNACalib2 and RDF into DNACalib2Lib and their test suites into
# DNACalib2LibTest, each at the revision pinned below, from local clones of
# the repositories:
#
#   vendor-libraries.sh <repos-root> [<source-dir>]
#   vendor-libraries.sh --verify <repos-root> [<source-dir>]
#
# <repos-root>/<Repo> is a clone holding the pinned revision (fetch first);
# <source-dir> is the plugin's Source directory and defaults to the one this
# script sits in. Every destination directory is deleted and re-extracted, so
# a run is the pinned state exactly, and the plugin descriptor beside
# <source-dir> is given the pinned DNACalib2's version as its VersionName. --verify
# extracts into a temporary directory instead and compares it and that
# VersionName with <source-dir>, line endings ignored (a Perforce workspace
# may hold text files with CRLF): it lists every file that differs or exists
# on one side only and every entry of the module directories that is neither
# vendored nor one of the modules' own files, and fails if there is any.
#
# Layout: include/<lib> -> DNACalib2Lib/Public/<lib>, src/<lib> ->
# DNACalib2Lib/Private/<lib>, tests/<lib>tests -> DNACalib2LibTest/Private,
# without each suite's TestRunner.cpp (DNACalib2LibTestSuite.cpp runs them).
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

# RDF is the revision DNACalib2's cmake pins.
DNACALIB2_REV=v6.1.5
RDF_REV=v7.0.5

vendored="DNACalib2Lib/Public/dnacalib DNACalib2Lib/Private/dnacalib DNACalib2LibTest/Private/dnactests
DNACalib2Lib/Public/rdf DNACalib2Lib/Private/rdf DNACalib2LibTest/Private/rdftests"

# The module directories the vendored libraries live in, and the entries there that are the modules' own.
areas="DNACalib2Lib/Public DNACalib2Lib/Private DNACalib2LibTest/Private"
own="DNACalib2Lib/Public/DNACalib2Lib.h DNACalib2Lib/Private/DNACalib2Lib.cpp DNACalib2LibTest/Private/DNACalib2LibTest.cpp DNACalib2LibTest/Private/DNACalib2LibTestSuite.cpp"

version=$(git -C "$repos/DNACalib2" show "$DNACALIB2_REV:include/dnacalib/version/Version.h" | sed -n 's/^#define DNAC2_\(MAJOR\|MINOR\|PATCH\)_VERSION \([0-9]*\).*/\2/p' | paste -sd.)
case "$version" in
    [0-9]*.[0-9]*.[0-9]*) ;;
    *) echo "DNACalib2 $DNACALIB2_REV states no version" >&2; exit 1 ;;
esac
version_name="\"VersionName\": \"$version\""
descriptor=$source_dir/../DNACalib2.uplugin

if [ "$verify" -eq 1 ]; then
    out=$(mktemp -d)
    trap 'rm -rf "$out"' EXIT
else
    out=$source_dir
    for d in $vendored; do
        rm -rf "${out:?}/$d"
    done
fi
lib=$out/DNACalib2Lib
tests=$out/DNACalib2LibTest/Private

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

vendor DNACalib2 "$DNACALIB2_REV" dnacalib dnactests
vendor RDF "$RDF_REV" rdf rdftests

# Export patch: RDF is compiled into the DNACalib2Lib binary, so its Defs.h
# reads DNACalib2's DNAC2_BUILD_SHARED / DNAC2_SHARED pair instead of its own.
sed -i -e 's/\bRDF_BUILD_SHARED\b/DNAC2_BUILD_SHARED/g' -e 's/\bRDF_SHARED\b/DNAC2_SHARED/g' "$lib/Public/rdf/Defs.h"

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

echo "vendored into $source_dir: DNACalib2 $DNACALIB2_REV, RDF $RDF_REV -> DNACalib2Lib, DNACalib2LibTest"
