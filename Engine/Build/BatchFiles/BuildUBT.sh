#!/bin/bash

## Unreal Engine UnrealBuildTool build script
## Copyright Epic Games, Inc. All Rights Reserved.
## Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
##
## This script is expecting to exist in the Engine/Build/BatchFiles directory.  It will not work correctly
## if you copy it to a different location and run it.

## First, make sure the batch file exists in the folder we expect it to.  This is necessary in order to
## verify that our relative path to the /Engine/Source directory is correct
SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
pushd "$SCRIPT_DIR/../../Source" >/dev/null || exit 1

if [ ! -f ../Build/BatchFiles/BuildUBT.sh ]; then
  echo
  echo "BuildUBT ERROR: The script does not appear to be located in the /Engine/Build/BatchFiles directory.  This script must be run from within that directory."
  echo
  popd >/dev/null || exit 1
  exit 1
fi

if [ "$(uname)" = "Darwin" ]; then
  # Setup Environment
  source "$SCRIPT_DIR/Mac/SetupEnvironment.sh" -dotnet "$SCRIPT_DIR/Mac"
elif [ "$(uname)" = "Linux" ]; then
  # Setup Environment
  source "$SCRIPT_DIR/Linux/SetupEnvironment.sh" -dotnet "$SCRIPT_DIR/Linux"
fi

MSBuild_Verbosity="${1:-quiet}"

BUILD_RECORD_DIR=../Intermediate/Build/DotnetDepends/UnrealBuildTool
DOTNET_DEPENDS=../Binaries/DotNET/DotnetDepends/DotnetDepends.dll
# Each dotnet command below passes -p:Platform=AnyCPU, so that a Platform environment variable, which MSBuild reads as a
# property, can't make the build unoptimized or the build records see a change, as on Windows from a developer prompt.

PERFORM_REBUILD=0
PREPARED=0
if [ "$2" == "FORCE" ]; then
  PERFORM_REBUILD=1
  echo "Rebuilding: Force build requested"

elif [ "$2" == "PREPARED" ]; then
  # BuildUAT has checked UnrealBuildTool and prepared its build, in the same run as its own check
  PERFORM_REBUILD=1
  PREPARED=1

elif [ ! -f ../Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll ]; then
  PERFORM_REBUILD=1
  echo "Rebuilding: UnrealBuildTool assembly not found"

elif [ ! -f "$DOTNET_DEPENDS" ]; then
  PERFORM_REBUILD=1
  echo "Rebuilding: $DOTNET_DEPENDS not found, so UnrealBuildTool is built every time"

# Check whether anything UnrealBuildTool is built from has changed since the build records were written, and that its
# published files are all there. It prints why if so. With --prepare, the same run records what that build is about to
# read, as prepare does below when nothing is checked.
elif ! dotnet "$DOTNET_DEPENDS" check Programs/UnrealBuildTool/UnrealBuildTool.csproj "$BUILD_RECORD_DIR" ../Binaries/DotNET/UnrealBuildTool --prepare -p:Configuration=Development -p:Platform=AnyCPU; then
  PERFORM_REBUILD=1
  PREPARED=1
fi

if [ $PERFORM_REBUILD -eq 1 ]; then
  # Record what the build is about to read, before it reads it, so that the next run finds anything that changes
  # meanwhile. UnrealBuildTool is built either way, so a failure is a warning, and the next run builds it again.
  if [ $PREPARED -eq 0 ] && [ -f "$DOTNET_DEPENDS" ]; then
    dotnet "$DOTNET_DEPENDS" prepare Programs/UnrealBuildTool/UnrealBuildTool.csproj "$BUILD_RECORD_DIR" -p:Configuration=Development -p:Platform=AnyCPU
  fi

  # The records of the last build would vouch for a build that fails
  rm -rf "${BUILD_RECORD_DIR:?}"

  echo "Building UnrealBuildTool..."
  "$SCRIPT_DIR/DotnetRetry.sh" build Programs/UnrealBuildTool/UnrealBuildTool.csproj -c Development -p:Platform=AnyCPU -v "$MSBuild_Verbosity"
  if [ $? -ne 0 ]; then
    echo "UnrealBuildTool compilation failed"
    popd >/dev/null || exit 1
    exit 1
  fi

  echo "Publishing UnrealBuildTool..."
  if [ -d ../Binaries/DotNET/UnrealBuildTool ]; then
    rm -f ../Binaries/DotNET/UnrealBuildTool/* > /dev/null 2>&1
  fi
  if [ ! -d ../Binaries/DotNET/UnrealBuildTool ]; then
    mkdir -p ../Binaries/DotNET/UnrealBuildTool >/dev/null
  fi
  "$SCRIPT_DIR/DotnetRetry.sh" publish Programs/UnrealBuildTool/UnrealBuildTool.csproj -c Development -p:Platform=AnyCPU --output ../Binaries/DotNET/UnrealBuildTool --no-build -v "$MSBuild_Verbosity"
  if [ $? -ne 0 ]; then
    echo "UnrealBuildTool publish failed"
    popd >/dev/null || exit 1
    exit 1
  fi

  # Finish the records with what the build wrote, for the next run to check
  if [ -f "$DOTNET_DEPENDS" ]; then
    dotnet "$DOTNET_DEPENDS" complete Programs/UnrealBuildTool/UnrealBuildTool.csproj "$BUILD_RECORD_DIR"
  fi
else
  echo "UnrealBuildTool is up to date"
fi

popd >/dev/null || exit 1
exit 0
