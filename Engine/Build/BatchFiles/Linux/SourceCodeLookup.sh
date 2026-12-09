#!/bin/sh
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# Linux equivalent of Mac/SourceCodeLookup.sh.
#
# Looks up the source file and line number for a single demangled C++ symbol
# by reading the address with the toolchain's nm and resolving it with
# llvm-symbolizer (both bundled with the Linux toolchain), falling back to
# whatever nm/symbolizer is on PATH, then to addr2line from binutils.
#
# Args:
#   1 - FunctionName  Demangled symbol, e.g. "AActor::BeginPlay".
#   2 - SoFullPath    Absolute path to the loaded shared object.
#   3 - DebugFile     Optional separate file holding DWARF debug info.
#                     Defaults to SoFullPath, which is correct for Editor
#                     builds that keep DWARF inline in the .so.
#
# Stdout (on success): "<file>\t<line>\t<col>" on a single line.
#                      <col> is 0 when the symbolizer does not provide one.
# Exit codes:
#   0 - resolved
#   1 - SoFullPath missing
#   2 - symbol not found, or no nm available
#   3 - no symbolizer available
# A symbolizer that runs but cannot resolve the address prints a "??" file
# sentinel; the normalise step below suppresses that, so an unresolved lookup
# exits 0 with empty stdout and the caller detects it via its empty-output
# check, not the exit code.

FunctionName=$1
SoFullPath=$2
DebugFile=$3

if [ ! -f "$SoFullPath" ]; then
    echo "$SoFullPath does not exist" 1>&2
    exit 1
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

# Prefer the toolchain's tools so the feature works without system binutils and
# both navigation scripts share one nm; fall back to PATH, then to addr2line.
Nm=$(resolve_tool "${HostTriple}-nm" llvm-nm nm)
Symbolizer=$(resolve_tool llvm-symbolizer)

if [ -z "$Nm" ]; then
    echo "no nm found in the toolchain or on PATH" 1>&2
    exit 2
fi

# nm prints "<addr> <type> <demangled-symbol>". Match the symbol with awk
# doing a literal substring search plus an explicit word-boundary check; this
# avoids any regex-metacharacter hazard if FunctionName ever contains "(",
# ")", "+", "*", "?", ".", "[", "]", "$", or other characters that would be
# interpreted by grep.
Addr=$("$Nm" -C --defined-only "$DebugFile" 2>/dev/null \
        | awk -v f="$FunctionName" '
            {
                Pos = index($0, f)
                if (Pos > 0) {
                    Before = (Pos == 1) ? "" : substr($0, Pos - 1, 1)
                    After  = substr($0, Pos + length(f), 1)
                    if ((Before == "" || Before !~ /[A-Za-z0-9_]/) &&
                        (After  == "" || After  !~ /[A-Za-z0-9_]/)) {
                        print "0x"$1
                        exit
                    }
                }
            }')

if [ -z "$Addr" ]; then
    exit 2
fi

# Resolve the address to "<file>\t<line>\t<col>".  GNU pretty output from
# llvm-symbolizer is "<symbol> at <file>:<line>:<col>" on one line; addr2line
# (fallback) emits "<file>:<line>" with no column.  Either way we normalise
# to the tab-separated form so the C++ parser stays trivial.
NormaliseAwk='
    NR == 1 {
        sub(/^.* at /, "")
        sub(/ \(discriminator.*$/, "")
        n = length($0)
        # Find the last colon (column separator) and the one before it
        # (line separator).  Anything before the second-last colon is the
        # file path.
        lastColon = 0
        prevColon = 0
        for (i = n; i >= 1; i--) {
            if (substr($0, i, 1) == ":") {
                if (lastColon == 0) {
                    lastColon = i
                } else {
                    prevColon = i
                    break
                }
            }
        }
        if (prevColon > 0 && lastColon > prevColon) {
            file = substr($0, 1, prevColon - 1)
            line = substr($0, prevColon + 1, lastColon - prevColon - 1)
            col  = substr($0, lastColon + 1)
        } else if (lastColon > 0) {
            file = substr($0, 1, lastColon - 1)
            line = substr($0, lastColon + 1)
            col  = "0"
        } else {
            file = $0
            line = "0"
            col  = "0"
        }
        # llvm-symbolizer and addr2line print "??" for the file when the
        # address does not resolve.  Emit nothing in that case so the caller
        # sees empty stdout (its failure signal) instead of a bogus "??" path.
        if (file == "??" || file == "") { exit }
        if (line !~ /^[0-9]+$/) { line = "0" }
        if (col  !~ /^[0-9]+$/) { col  = "0" }
        printf "%s\t%s\t%s\n", file, line, col
        exit
    }
'

if [ -n "$Symbolizer" ]; then
    "$Symbolizer" --obj="$DebugFile" --output-style=GNU --pretty-print --no-inlines "$Addr" \
        | awk "$NormaliseAwk"
    exit 0
fi

AddrFallback=$(resolve_tool "${HostTriple}-addr2line" llvm-addr2line addr2line)
if [ -n "$AddrFallback" ]; then
    "$AddrFallback" -e "$DebugFile" "$Addr" | awk "$NormaliseAwk"
    exit 0
fi

echo "no llvm-symbolizer or addr2line found in the toolchain or on PATH" 1>&2
exit 3
