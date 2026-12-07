#!/usr/bin/env bash
# Copyright Epic Games, Inc. All Rights Reserved.
#
# Copies the MHTech libraries the RigLogic5 plugin compiles from source into
# its modules, each at the revision pinned below, from local clones of the
# repositories:
#
#   vendor-libraries.sh <repos-root> [<source-dir>]
#   vendor-libraries.sh --verify <repos-root> [<source-dir>]
#
# <repos-root>/<Repo> is a clone holding the pinned revision (fetch first);
# <source-dir> is the plugin's Source directory and defaults to the one this
# script sits in. Everything is extracted into a staging directory first; a
# run then replaces every destination directory by its staged one, so it is
# the pinned state exactly and a run that fails leaves <source-dir> as it
# was; the revisions are written to DNA3Lib/Public/DNA3VendoredRevisions.h
# alone. --verify compares the staged extraction with <source-dir> instead,
# line endings ignored: it lists every
# file that differs or exists on one side only and every entry of
# <source-dir> and of the library modules that is neither vendored nor the
# plugin's own, and fails if there is any. Either way the script refuses to
# run while a revision is behind a consumer's pin of it.
#
# The layout mirrors the repositories, tier first: include/public/<lib>
# (include/<lib> in RigLogic 5 and DNA3Tools) -> <Module>/Public/<lib>,
# src/<lib> -> <Module>/Private/src/<lib>, and a non-public header tier
# include/<tier>/<lib> -> <Module>/Private/<tier>/<lib>, so that no include
# line changes. One module per set of libraries whose source basenames do not collide,
# since UBT refuses two sources of one name in one module: DNA3Lib (N2IO,
# DNA3, dna3algo), RL5Lib (RigLogic 5) and DNA3ToolsLib.
# ArrayView, PolyAlloc, TDM, TRiO, TRiMD, the legacy DNA, Terse and
# StatusCode are the RigLogic plugin's, held by its RigLogicLib,
# RDF the DNACalib2 plugin's and RAF the GeneSplicer plugin's, each
# vendored by its plugin's script. The non-public tiers are DNA3's
# extension-author headers (extension) and N2IO's internal ones (internal),
# which only the library TUs and DNA3Tools include.
# DNA3Tools contributes its library sources alone (the CMake SOURCES list),
# never the tool mains.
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

# Pins. A consumer's pin bounds the stack under it from below: the script
# refuses to run unless N2IO and DNA3 are the revisions RigLogic 5's
# cmake/RL5Dependencies.cmake pins or descendants of them, DNA3Tools is the one
# its tests/rl5parity pins or a descendant, the N2IO and DNA3 DNA3Tools pins
# and the N2IO DNA3 pins are those revisions or ancestors of them, and the
# TRiMD and TDM the RigLogic
# plugin's script pins are the ones RigLogic 5's cmake does. TRiO, the legacy
# DNA, Terse and StatusCode are whatever RigLogicLib holds, RDF and RAF
# whatever DNACalib2Lib and GeneSplicerLib hold.
N2IO_REV=f5fda2a9255e20981fd3a0203c128109e1bdd4ba
DNA3_REV=3f3eebf3d748649096e488773968df900b544dbe
DNA3TOOLS_REV=c4512c4b96f542f1a86a10c1fa0ad0ccbee56b21
RIGLOGIC5_REV=70f2371d7e3f8845e163af0aff015163a87ccf86

# extract <repo> <rev> <destination-dir> <strip-components> <path-in-repo>...
extract() {
    local repo=$1 rev=$2 dest=$3 strip=$4
    shift 4
    mkdir -p "$dest"
    git -C "$repos/$repo" archive "$rev" "$@" | tar -x -C "$dest" --strip-components="$strip"
}

# reaches <repo> <whose pins> <revision> <pin> <relation>: <revision> is
# <pin> (relation equal) or a descendant of it (relation descendant); a
# revision the clone does not resolve, or no clone, is no match. Every check
# prints its relation, so a run records whether the set is the consumers'
# pins exactly.
reaches() {
    local one other
    if ! one=$(git -C "$repos/$1" rev-parse --verify -q "$3^{commit}") || ! other=$(git -C "$repos/$1" rev-parse --verify -q "$4^{commit}"); then
        echo "$1, $2: '$3' or '$4' does not resolve" >&2
        exit 1
    fi
    if [ "$one" = "$other" ]; then
        echo "pin $1, $2: equal"
    elif [ "$5" = descendant ] && git -C "$repos/$1" merge-base --is-ancestor "$other" "$one"; then
        echo "pin $1, $2: $3 descends from $4"
    else
        echo "$1, $2: '$3' is not '$4' and $5 is asked" >&2
        exit 1
    fi
}
rl5_pin() {
    git -C "$repos/RigLogic5" show "$RIGLOGIC5_REV:$1" | sed -n "s/^set($2 \\(.*\\))\$/\\1/p"
}
riglogic_pin() {
    sed -n "s/^$1=//p" "$here/../../RigLogic/Source/vendor-libraries.sh"
}
# declared_pin <repo> <revision> <name>: the GIT_TAG of the FetchContent_Declare(<name> in <repo>'s CMakeLists.txt.
declared_pin() {
    git -C "$repos/$1" show "$2:CMakeLists.txt" | sed -n "/^FetchContent_Declare($3\$/,/GIT_SHALLOW/s/^ *GIT_TAG \\([0-9a-f]*\\)\$/\\1/p"
}
reaches N2IO "this script and RigLogic 5" "$N2IO_REV" "$(rl5_pin cmake/RL5Dependencies.cmake RL5_N2IO_GIT_TAG)" descendant
reaches DNA3 "this script and RigLogic 5" "$DNA3_REV" "$(rl5_pin cmake/RL5Dependencies.cmake RL5_DNA3_GIT_TAG)" descendant
reaches DNA3Tools "this script and RigLogic 5's parity test" "$DNA3TOOLS_REV" "$(rl5_pin tests/rl5parity/CMakeLists.txt RL5_DNA3TOOLS_GIT_TAG)" descendant
reaches N2IO "this script and DNA3Tools" "$N2IO_REV" "$(declared_pin DNA3Tools "$DNA3TOOLS_REV" n2io)" descendant
reaches DNA3 "this script and DNA3Tools" "$DNA3_REV" "$(declared_pin DNA3Tools "$DNA3TOOLS_REV" dna3)" descendant
reaches N2IO "this script and DNA3" "$N2IO_REV" "$(declared_pin DNA3 "$DNA3_REV" n2io)" descendant
reaches TRiMD "the RigLogic plugin's script and RigLogic 5" "$(riglogic_pin TRIMD_REV)" "$(rl5_pin cmake/RL5Dependencies.cmake RL5_TRIMD_GIT_TAG)" equal
reaches TDM "the RigLogic plugin's script and RigLogic 5" "$(riglogic_pin TDM_REV)" "$(rl5_pin cmake/RL5Dependencies.cmake RL5_TDM_GIT_TAG)" equal

vendored="DNA3Lib/Public/n2io DNA3Lib/Private/n2io_internal/n2io DNA3Lib/Public/dna3 DNA3Lib/Private/extension/dna3 DNA3Lib/Private/src/dna3
DNA3Lib/Public/dna3algo DNA3Lib/Private/src/dna3algo
RL5Lib/Public/riglogic5 RL5Lib/Private/src/riglogic5
DNA3ToolsLib/Public/dna3tools DNA3ToolsLib/Private/src/dna3tools"
# The directories checked entry by entry, <source-dir> itself (.) and the library modules with their tier
# directories, and the entries there that are the plugin's own.
areas=". DNA3Lib DNA3Lib/Public DNA3Lib/Private DNA3Lib/Private/src DNA3Lib/Private/extension DNA3Lib/Private/n2io_internal
RL5Lib RL5Lib/Public RL5Lib/Private RL5Lib/Private/src
DNA3ToolsLib DNA3ToolsLib/Public DNA3ToolsLib/Private DNA3ToolsLib/Private/src"
own="vendor-libraries.sh DNA3Module DNA3Editor DNA3Converter RL5Module RL5Developer RigLogic5Tests RL5ExpectedOutputs
DNA3Lib/DNA3Lib.Build.cs DNA3Lib/Public/DNA3Lib.h DNA3Lib/Public/DNA3VendoredRevisions.h DNA3Lib/Private/DNA3Lib.cpp
RL5Lib/RL5Lib.Build.cs RL5Lib/Public/RL5Lib.h RL5Lib/Private/RL5Lib.cpp
DNA3ToolsLib/DNA3ToolsLib.Build.cs DNA3ToolsLib/Public/DNA3ToolsLib.h DNA3ToolsLib/Private/DNA3ToolsLib.cpp"

out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
lib=$out/DNA3Lib
rl5=$out/RL5Lib
tools=$out/DNA3ToolsLib

extract N2IO "$N2IO_REV" "$lib/Public" 2 include/public/n2io
extract N2IO "$N2IO_REV" "$lib/Private" 1 include/internal/n2io
# The engine's submit check takes a directory named internal only as Internal, the name of a module's own tier.
mv "$lib/Private/internal" "$lib/Private/n2io_internal"
extract DNA3 "$DNA3_REV" "$lib/Public" 2 include/public/dna3
extract DNA3 "$DNA3_REV" "$lib/Private" 1 include/extension/dna3
extract DNA3 "$DNA3_REV" "$lib/Private" 0 src/dna3
extract DNA3 "$DNA3_REV" "$lib/Public" 2 include/public/dna3algo
extract DNA3 "$DNA3_REV" "$lib/Private" 0 src/dna3algo
extract RigLogic5 "$RIGLOGIC5_REV" "$rl5/Public" 1 include/riglogic5
extract RigLogic5 "$RIGLOGIC5_REV" "$rl5/Private" 0 src/riglogic5

extract DNA3Tools "$DNA3TOOLS_REV" "$tools/Public" 1 include/dna3tools
dna3tools_sources=$(git -C "$repos/DNA3Tools" show "$DNA3TOOLS_REV:CMakeLists.txt" | sed -n '/^set(SOURCES/,/)[[:space:]]*$/p' | grep -o 'src/dna3tools/[A-Za-z0-9_/]*\.cpp')
dna3tools_headers=$(git -C "$repos/DNA3Tools" ls-tree -r --name-only "$DNA3TOOLS_REV" -- src/dna3tools | grep '\.h$')
# shellcheck disable=SC2086
extract DNA3Tools "$DNA3TOOLS_REV" "$tools/Private" 0 $dna3tools_sources $dna3tools_headers

# The revisions as string macros, for the asset provenance the plugin records.
revisions=DNA3Lib/Public/DNA3VendoredRevisions.h
{
    echo "// Copyright Epic Games, Inc. All Rights Reserved."
    echo
    echo "// Generated by Source/vendor-libraries.sh: the revision of every library compiled into the plugin."
    echo
    echo "#pragma once"
    echo
    echo "#define DNA3LIB_N2IO_REVISION \"$N2IO_REV\""
    echo "#define DNA3LIB_DNA3_REVISION \"$DNA3_REV\""
    echo "#define DNA3LIB_DNA3TOOLS_REVISION \"$DNA3TOOLS_REV\""
    echo "#define DNA3LIB_RIGLOGIC5_REVISION \"$RIGLOGIC5_REV\""
} > "$out/$revisions"

if [ "$verify" -eq 1 ]; then
    differences=$(for d in $vendored; do
        diff -rq --strip-trailing-cr "$out/$d" "$source_dir/$d" 2>&1 || true
    done
    diff -q --strip-trailing-cr "$out/$revisions" "$source_dir/$revisions" 2>&1 || true
    for area in $areas; do
        for entry in "$source_dir/$area"/*; do
            name=$area/$(basename "$entry")
            name=${name#./}
            case " $(echo $vendored $areas $own) " in
                *" $name "*) ;;
                *) echo "$source_dir/$name is neither vendored nor the plugin's own" ;;
            esac
        done
    done)
    if [ -n "$differences" ]; then
        echo "$differences" | sed -e "s#$out/#pinned: #g" -e "s#$source_dir/#tree: #g"
        echo "$source_dir differs from the pinned state" >&2
        exit 1
    fi
    echo "$source_dir is the pinned state"
    exit 0
fi

for d in $vendored; do
    rm -rf "${source_dir:?}/$d"
    mkdir -p "$(dirname "$source_dir/$d")"
    mv "$out/$d" "$source_dir/$d"
done
cp "$out/$revisions" "$source_dir/$revisions"

echo "vendored into $source_dir:"
echo "  N2IO $N2IO_REV, DNA3 $DNA3_REV -> DNA3Lib"
echo "  RigLogic5 $RIGLOGIC5_REV -> RL5Lib"
echo "  DNA3Tools $DNA3TOOLS_REV -> DNA3ToolsLib"
