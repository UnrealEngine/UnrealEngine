#!/usr/bin/env bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Copies the libraries the RigLogic plugin compiles from source into
# RigLogicLib and their test suites into RigLogicLibTest, each at the revision
# pinned below, from local clones of the repositories:
#
#   vendor-libraries.sh <repos-root> [<source-dir>]
#   vendor-libraries.sh --verify <repos-root> [<source-dir>]
#
# <repos-root>/<Repo> is a clone holding the pinned revision (fetch first);
# <source-dir> is the plugin's Source directory and defaults to the one this
# script sits in. Every destination directory is deleted and re-extracted, so
# a run is the pinned state exactly, and the plugin descriptor beside
# <source-dir> is given the pinned RigLogic's version as its VersionName. --verify
# extracts into a temporary directory instead and compares it and that
# VersionName with <source-dir>, line endings ignored (a Perforce workspace
# may hold text files with CRLF): it lists every file that differs or exists
# on one side only and every entry of the module directories that is neither
# vendored nor one of the modules' own files, and fails if there is any.
#
# Layout: include/<lib> -> RigLogicLib/Public/<lib>, src/<lib> ->
# RigLogicLib/Private/<lib>, tests/<lib>tests -> RigLogicLibTest/Private,
# without each suite's TestRunner.cpp (RigLogicLibTestSuite.cpp runs them).
# A module compiles every source in its directory, so a test source that
# upstream builds outside its main suite stays out: TRiMD's
# TestFPModelRegionsOff.cpp, a program of its own that drops the floating
# point region opt-in its siblings take; PolyAlloc's refused directory, whose
# sources upstream compiles one by one to see each refused (the engine's
# standard libraries refuse none, and together they define one function
# several times); and PolyAlloc's TestPolyAllocatorDeath.cpp, which ends its
# process and so needs a runner of its own.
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

# Pins: RigLogic and the revisions its cmake/RLDependencies.cmake names.
RIGLOGIC_REV=v14.2.4
DNA_REV=v11.1.5
TRIO_REV=v5.0.6
TDM_REV=v8.1.1
TERSE_REV=v4.0.1
TRIMD_REV=v3.1.2
POLYALLOC_REV=v2.0.4
STATUSCODE_REV=v1.2.21
ARRAYVIEW_REV=v1.1.11

vendored="RigLogicLib/Public/riglogic RigLogicLib/Private/riglogic RigLogicLibTest/Private/rltests
RigLogicLib/Public/dna RigLogicLib/Private/dna RigLogicLibTest/Private/dnatests
RigLogicLib/Public/trio RigLogicLib/Private/trio RigLogicLibTest/Private/triotests
RigLogicLib/Public/tdm RigLogicLibTest/Private/tdmtests
RigLogicLib/Public/terse RigLogicLibTest/Private/tersetests
RigLogicLib/Public/trimd RigLogicLibTest/Private/trimdtests
RigLogicLib/Public/pma RigLogicLib/Private/pma RigLogicLibTest/Private/pmatests
RigLogicLib/Public/status RigLogicLib/Private/status RigLogicLibTest/Private/sctests
RigLogicLib/Public/arrayview RigLogicLibTest/Private/arrayviewtests"

# The module directories the vendored libraries live in, and the entries there that are the modules' own.
areas="RigLogicLib/Public RigLogicLib/Private RigLogicLibTest/Private"
own="RigLogicLib/Public/ArchiveMemoryStream.h RigLogicLib/Public/FMemoryResource.h RigLogicLib/Public/RigLogicLib.h RigLogicLib/Private/ArchiveMemoryStream.cpp RigLogicLib/Private/RigLogicLib.cpp RigLogicLibTest/Private/RigLogicLibTest.cpp RigLogicLibTest/Private/RigLogicLibTestSuite.cpp"

version=$(git -C "$repos/RigLogic" show "$RIGLOGIC_REV:include/riglogic/version/Version.h" | sed -n 's/^#define RL_\(MAJOR\|MINOR\|PATCH\)_VERSION \([0-9]*\).*/\2/p' | paste -sd.)
case "$version" in
    [0-9]*.[0-9]*.[0-9]*) ;;
    *) echo "RigLogic $RIGLOGIC_REV states no version" >&2; exit 1 ;;
esac
version_name="\"VersionName\": \"$version\""
descriptor=$source_dir/../RigLogic.uplugin

if [ "$verify" -eq 1 ]; then
    out=$(mktemp -d)
    trap 'rm -rf "$out"' EXIT
else
    out=$source_dir
    for d in $vendored; do
        rm -rf "${out:?}/$d"
    done
fi
lib=$out/RigLogicLib
tests=$out/RigLogicLibTest/Private

# extract <repo> <rev> <destination-dir> <path-in-repo> [<excluded-name>...]
extract() {
    local repo=$1 rev=$2 dest=$3 path=$4
    shift 4
    local excluded=(--exclude=TestRunner.cpp)
    local name
    for name in "$@"; do
        excluded+=("--exclude=$name")
    done
    mkdir -p "$dest"
    git -C "$repos/$repo" archive "$rev" "$path" | tar -x -C "$dest" --strip-components=1 "${excluded[@]}"
}

# vendor <repo> <rev> <lib> <tests> [<excluded-test-name>...]: a header-only
# library has no src/<lib>.
vendor() {
    local repo=$1 rev=$2 name=$3 suite=$4
    shift 4
    extract "$repo" "$rev" "$lib/Public" "include/$name"
    if git -C "$repos/$repo" cat-file -e "$rev:src/$name" 2>/dev/null; then
        extract "$repo" "$rev" "$lib/Private" "src/$name"
    fi
    extract "$repo" "$rev" "$tests" "tests/$suite" "$@"
}

vendor RigLogic "$RIGLOGIC_REV" riglogic rltests
vendor DNA "$DNA_REV" dna dnatests
vendor TRiO "$TRIO_REV" trio triotests
vendor TDM "$TDM_REV" tdm tdmtests
vendor Terse "$TERSE_REV" terse tersetests
vendor TRiMD "$TRIMD_REV" trimd trimdtests TestFPModelRegionsOff.cpp
vendor PolyAlloc "$POLYALLOC_REV" pma pmatests refused TestPolyAllocatorDeath.cpp
vendor StatusCode "$STATUSCODE_REV" status sctests
vendor ArrayView "$ARRAYVIEW_REV" arrayview arrayviewtests

# Export patch, as RigLogic's cmake/RLPatchExports.cmake does for its engine
# snapshot: every library is compiled into the one RigLogicLib binary, so each
# Defs.h reads RigLogic's RL_BUILD_SHARED / RL_SHARED pair instead of its own.
# patch_exports <lib> <definition-prefix>
patch_exports() {
    sed -i -e "s/\\b$2_BUILD_SHARED\\b/RL_BUILD_SHARED/g" -e "s/\\b$2_SHARED\\b/RL_SHARED/g" "$lib/Public/$1/Defs.h"
}
patch_exports pma PMA
patch_exports status SC
patch_exports trio TRIO
patch_exports dna DNA

# Engine patches: changes made in the engine tree that the pinned revisions do
# not hold. A re-pin drops each one the new revision already contains.
sed -i -e 's/^    void SetUp() {$/    void SetUp() override {/' -e 's/^    void TearDown() {$/    void TearDown() override {/' "$tests/triotests/TestStreams.h"
# A constructor's virtual call runs the class's own override: the call names it.
sed -i -e 's/^    resetInputBuffer();$/    StandardControlsInputInstance::resetInputBuffer();/' "$lib/Private/riglogic/controls/instances/StandardControlsInputInstance.cpp"
# The float operator~ starts from the all-ones value its double twin uses, not from a zero register compared with itself.
sed -i -e '/^FORCE_INLINE TF256<Mode, Meta> operator~(const TF256<Mode, Meta>& rhs) {$/,/^}$/{/^    result = (result == result);$/d;s/^    TF256<Mode, Meta> result{};$/    TF256<Mode, Meta> result{_mm256_castsi256_ps(_mm256_set1_epi32(-1))};/}' "$lib/Public/trimd/AVX.h"
sed -i -e '/^FORCE_INLINE TF512<Mode, Meta> operator~(const TF512<Mode, Meta>& rhs) {$/,/^}$/{/^    result = (result == result);$/d;s/^    TF512<Mode, Meta> result{};$/    TF512<Mode, Meta> result{_mm512_castsi512_ps(_mm512_set1_epi32(-1))};/}' "$lib/Public/trimd/AVX512.h"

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

echo "vendored into $source_dir:"
echo "  RigLogic $RIGLOGIC_REV, DNA $DNA_REV, TRiO $TRIO_REV, TDM $TDM_REV, Terse $TERSE_REV,"
echo "  TRiMD $TRIMD_REV, PolyAlloc $POLYALLOC_REV, StatusCode $STATUSCODE_REV, ArrayView $ARRAYVIEW_REV"
echo "  -> RigLogicLib, RigLogicLibTest"
