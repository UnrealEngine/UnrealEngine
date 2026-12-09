#!/bin/sh
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# Sourced helper (not executed on its own) for SourceCodeLookup.sh and
# SourceCodeGather.sh.  Locates the engine's Linux toolchain so both scripts
# resolve nm and the symbolizer the same way, and so they keep working on hosts
# with no system binutils.  The two must agree on nm: SourceCodeGather.sh
# demangles the menu of names and SourceCodeLookup.sh re-derives addresses from
# them, so a single shared nm keeps them in sync regardless of which demangler
# it is.  Today the toolchain provides nm only as GNU binutils "<triple>-nm",
# not llvm-nm; but it is migrating to llvm-* tools (llvm-ar, llvm-objcopy and
# llvm-symbolizer already ship), so the callers list llvm-nm as a forward-
# compatible candidate too.  llvm-symbolizer is unprefixed.
#
# Expects EngineDir to be set by the sourcing script.
# Provides:
#   ToolchainBin  - the toolchain "bin" dir holding the tools, or empty.
#   resolve_tool  - echo the first of several candidate tool names that exists,
#                   checking the toolchain bin before PATH; echoes nothing if
#                   none exist.

# The toolchain directory is host-arch specific: Linux_x64/<sdk>/x86_64-...
# today, Linux_arm64/<sdk>/aarch64-... when host-aarch64 lands.  Map "uname -m"
# to both pieces so this stays correct once that flips.
HostArch=$(uname -m)
case "$HostArch" in
    x86_64|amd64)
        HostSdkDir="Linux_x64"
        HostTriple="x86_64-unknown-linux-gnu"
        ;;
    aarch64|arm64)
        HostSdkDir="Linux_arm64"
        # Matches UEBuildLinux.cs's UnrealArch.Arm64 -> "aarch64-unknown-linux-gnueabi" mapping.
        HostTriple="aarch64-unknown-linux-gnueabi"
        ;;
    *)
        HostSdkDir=
        HostTriple=
        ;;
esac

# Read the pinned toolchain version when a config exists for this host.  Used
# to prefer the exact version UBT would pick; we still glob v* as a fallback.
SDKVersion=
for SDKConfig in \
        "$EngineDir/Config/$HostSdkDir/${HostSdkDir}_SDK.json" \
        "$EngineDir/Config/Linux/Linux_SDK.json"; do
    if [ -f "$SDKConfig" ]; then
        SDKVersion=$(sed -n 's/.*"MainVersion"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
                         "$SDKConfig" \
                         | head -n1)
        if [ -n "$SDKVersion" ]; then
            break
        fi
    fi
done

# Locate the toolchain bin dir under one root.  A root is either a version dir
# (LINUX_MULTIARCH_ROOT points straight at one) or a parent holding v* subdirs
# (in-tree SDK, AutoSDK).  Try the pinned version first, then any v*.  A dir is
# accepted when it holds llvm-symbolizer; the binutils tools sit beside it.
find_toolchain_bin() {
    SearchRoot=$1
    [ -n "$SearchRoot" ] || return 1
    for BinDir in \
            "$SearchRoot/$HostTriple/bin" \
            "$SearchRoot/$SDKVersion/$HostTriple/bin" \
            "$SearchRoot"/v*/"$HostTriple"/bin; do
        if [ -x "$BinDir/llvm-symbolizer" ]; then
            ToolchainBin=$BinDir
            return 0
        fi
    done
    return 1
}

# Echo the first of several candidate tool names that exists, checking the
# toolchain bin (in the given order) before falling back to PATH (same order).
# Preferring the toolchain copy keeps the tool present without system binutils
# and keeps both navigation scripts on one nm.  Echoes nothing if none exist.
resolve_tool() {
    for Name in "$@"; do
        if [ -n "$ToolchainBin" ] && [ -x "$ToolchainBin/$Name" ]; then
            printf '%s\n' "$ToolchainBin/$Name"
            return 0
        fi
    done
    for Name in "$@"; do
        Resolved=$(command -v "$Name") && { printf '%s\n' "$Resolved"; return 0; }
    done
    return 1
}

# Search the same locations as UBT's LinuxPlatformSDK, in the same order: an
# explicit multi-arch root, then AutoSDK under UE_SDKS_ROOT, then the in-tree
# SDK.  Tools not found here fall back to PATH via resolve_tool.
ToolchainBin=
if [ -n "$HostSdkDir" ]; then
    find_toolchain_bin "$LINUX_MULTIARCH_ROOT"
fi
if [ -z "$ToolchainBin" ] && [ -n "$UE_SDKS_ROOT" ] && [ -n "$HostSdkDir" ]; then
    find_toolchain_bin "$UE_SDKS_ROOT/HostLinux/$HostSdkDir"
fi
if [ -z "$ToolchainBin" ] && [ -n "$HostSdkDir" ]; then
    find_toolchain_bin "$EngineDir/Extras/ThirdPartyNotUE/SDKs/HostLinux/$HostSdkDir"
fi
