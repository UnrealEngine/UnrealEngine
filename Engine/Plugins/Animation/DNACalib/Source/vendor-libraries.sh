#!/usr/bin/env bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Copies DNACalib into DNACalibLib and its test suite into DNACalibLibTest at
# the revision pinned below, from a local clone of the repository:
#
#   vendor-libraries.sh <repos-root> [<source-dir>]
#   vendor-libraries.sh --verify <repos-root> [<source-dir>]
#
# <repos-root>/DNACalib is a clone holding the pinned revision (fetch first);
# <source-dir> is the plugin's Source directory and defaults to the one this
# script sits in. Every destination directory is deleted and re-extracted, so
# a run is the pinned state exactly, and the plugin descriptor beside
# <source-dir> is given the pinned DNACalib's version as its VersionName. --verify
# extracts into a temporary directory instead and compares it and that
# VersionName with <source-dir>, line endings ignored (a Perforce workspace
# may hold text files with CRLF): it lists every file that differs or exists
# on one side only and every entry of the module directories that is neither
# vendored nor one of the modules' own files, and fails if there is any.
#
# Layout: include/dnacalib -> DNACalibLib/Public, src/dnacalib ->
# DNACalibLib/Private, tests/dnactests -> DNACalibLibTest/Private, without the
# suite's TestRunner.cpp (DNACalibLibTestSuite.cpp runs it). The libraries
# DNACalib builds on are the RigLogic plugin's RigLogicLib.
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

DNACALIB_REV=v7.1.4

vendored="DNACalibLib/Public/dnacalib DNACalibLib/Private/dnacalib DNACalibLibTest/Private/dnactests"

# The module directories the vendored libraries live in, and the entries there that are the modules' own.
areas="DNACalibLib/Public DNACalibLib/Private DNACalibLibTest/Private"
own="DNACalibLib/Public/DNACalibLib.h DNACalibLib/Private/DNACalibLib.cpp DNACalibLibTest/Private/DNACalibLibTest.cpp DNACalibLibTest/Private/DNACalibLibTestSuite.cpp"

version=$(git -C "$repos/DNACalib" show "$DNACALIB_REV:include/dnacalib/version/Version.h" | sed -n 's/^#define DNAC_\(MAJOR\|MINOR\|PATCH\)_VERSION \([0-9]*\).*/\2/p' | paste -sd.)
case "$version" in
    [0-9]*.[0-9]*.[0-9]*) ;;
    *) echo "DNACalib $DNACALIB_REV states no version" >&2; exit 1 ;;
esac
version_name="\"VersionName\": \"$version\""
descriptor=$source_dir/../DNACalib.uplugin

if [ "$verify" -eq 1 ]; then
    out=$(mktemp -d)
    trap 'rm -rf "$out"' EXIT
else
    out=$source_dir
    for d in $vendored; do
        rm -rf "${out:?}/$d"
    done
fi

# extract <repo> <rev> <destination-dir> <path-in-repo>
extract() {
    mkdir -p "$3"
    git -C "$repos/$1" archive "$2" "$4" | tar -x -C "$3" --strip-components=1 --exclude=TestRunner.cpp
}

extract DNACalib "$DNACALIB_REV" "$out/DNACalibLib/Public" include/dnacalib
extract DNACalib "$DNACALIB_REV" "$out/DNACalibLib/Private" src/dnacalib
extract DNACalib "$DNACALIB_REV" "$out/DNACalibLibTest/Private" tests/dnactests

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

echo "vendored into $source_dir: DNACalib $DNACALIB_REV -> DNACalibLib, DNACalibLibTest"
