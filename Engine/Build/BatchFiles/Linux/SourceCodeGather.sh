#!/bin/sh
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# Enumerates every demangled "ClassName::Method" symbol defined in a shared
# object, for FSourceCodeNavigationImpl::GatherFunctions on Linux.
#
# Args:
#   1 - ClassName     C++ class to enumerate, e.g. "AActor".
#   2 - SoFullPath    Absolute path to the loaded shared object.
#   3 - DebugFile     Optional separate file holding DWARF debug info.
#                     Defaults to SoFullPath, which is correct for Editor
#                     builds that keep DWARF inline in the .so.
#
# Stdout: one "ClassName::Method" per line, no argument list, deduplicated.
# Exit codes:
#   0 - success (output may be empty)
#   1 - SoFullPath missing

ClassName=$1
SoFullPath=$2
DebugFile=$3

if [ ! -f "$SoFullPath" ]; then
    echo "$SoFullPath does not exist" 1>&2
    exit 1
fi

# Nothing to enumerate without a class name.  The editor caller guarantees a
# non-empty class, but an empty one here would make the awk "ClassName::" filter
# match every "::"-prefixed symbol, so bail cleanly for direct/script callers.
if [ -z "$ClassName" ]; then
    exit 0
fi

# Pick the debug file. Caller-supplied path wins. Otherwise look for a sidecar
# "<basename>.debug" next to the .so (the convention LinuxToolChain emits),
# then fall back to the .so itself (Editor builds with inline DWARF).
if [ -z "$DebugFile" ] || [ ! -f "$DebugFile" ]; then
    SidecarDebug="${SoFullPath%.so}.debug"
    if [ -f "$SidecarDebug" ]; then
        DebugFile=$SidecarDebug
    else
        DebugFile=$SoFullPath
    fi
fi

ScriptDir=$(cd "$(dirname "$0")" && pwd)
EngineDir=$(cd "$ScriptDir/../../.." && pwd)
. "$ScriptDir/SourceCodeToolchain.sh"

# Prefer the toolchain's nm so it is present without system binutils and matches
# the nm SourceCodeLookup.sh uses.  With no nm at all there is nothing to list.
Nm=$(resolve_tool "${HostTriple}-nm" llvm-nm nm)
if [ -z "$Nm" ]; then
    exit 0
fi

# nm output is "<addr> <type> <demangled-symbol>". After stripping the prefix
# we keep only lines whose demangled symbol begins with "ClassName::" and
# print the symbol with its argument list removed.  The argument list is the
# final parenthesized group, so we find the last ")" and match it back to its
# "(".  Scanning from the right handles function-pointer parameters and
# operator names ("operator()", "operator<", "operator<<") uniformly, and
# trailing "const"/"&"/"noexcept" qualifiers fall away with the arg list.
"$Nm" -C --defined-only "$DebugFile" 2>/dev/null \
    | awk -v Class="$ClassName" '
        {
            # Drop the leading "<addr> <type> " columns; what remains is the
            # full demangled symbol.
            sub(/^[^[:space:]]+[[:space:]]+[^[:space:]]+[[:space:]]+/, "")
        }
        # Require an exact "ClassName::" prefix (not a nested namespace or
        # template argument that happens to contain the class name).
        index($0, Class"::") == 1 {
            Close = 0
            for (i = length($0); i >= 1; i--) {
                if (substr($0, i, 1) == ")") {
                    Close = i
                    break
                }
            }
            # No argument list (e.g. a static data member): print as-is.
            if (Close == 0) {
                print $0
                next
            }
            Depth = 0
            Open = 0
            for (i = Close; i >= 1; i--) {
                Ch = substr($0, i, 1)
                if (Ch == ")") {
                    Depth++
                } else if (Ch == "(") {
                    Depth--
                    if (Depth == 0) {
                        Open = i
                        break
                    }
                }
            }
            if (Open > 1) {
                print substr($0, 1, Open - 1)
            } else {
                print $0
            }
        }
    ' \
    | sort -u
