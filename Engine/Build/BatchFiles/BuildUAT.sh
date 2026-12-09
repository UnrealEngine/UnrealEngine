#!/bin/bash

## Unreal Engine AutomationTool build script
## Copyright Epic Games, Inc. All Rights Reserved.
## Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
##
## This script is expecting to exist in the Engine/Build/BatchFiles directory.  It will not work correctly
## if you copy it to a different location and run it.

## First, make sure the batch file exists in the folder we expect it to.  This is necessary in order to
## verify that our relative path to the /Engine/Source directory is correct
SCRIPT_DIR=$(cd "`dirname "$0"`" && pwd)
pushd "$SCRIPT_DIR/../../Source" >/dev/null

if [ ! -f ../Build/BatchFiles/BuildUAT.sh ]; then
  echo
  echo "BuildUAT ERROR: The script does not appear to be located in the /Engine/Build/BatchFiles directory.  This script must be run from within that directory."
  echo
  popd >/dev/null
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

BUILD_RECORD_DIR=../Intermediate/Build/DotnetDepends/AutomationTool
DOTNET_DEPENDS=../Binaries/DotNET/DotnetDepends/DotnetDepends.dll
# Each dotnet command below passes -p:Platform=AnyCPU, so that a Platform environment variable, which MSBuild reads as a
# property, can't make the build unoptimized or the build records see a change, as on Windows from a developer prompt.

PERFORM_REBUILD=0
PREPARED=0
CHECK_RESULT=0
if [ "$2" == "FORCE" ]; then
  PERFORM_REBUILD=1
  echo "Rebuilding: Force build requested"

elif [ ! -f ../Binaries/DotNET/AutomationTool/AutomationTool.dll ]; then
  PERFORM_REBUILD=1
  echo "Rebuilding: AutomationTool assembly not found"

elif [ ! -f ../Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll ]; then
  PERFORM_REBUILD=1
  echo "Rebuilding: UnrealBuildTool assembly not found"

elif [ ! -f "$DOTNET_DEPENDS" ]; then
  PERFORM_REBUILD=1
  echo "Rebuilding: $DOTNET_DEPENDS not found, so AutomationTool is built every time"

else
  # Check whether anything AutomationTool is built from has changed since the build records were written, and that its
  # published files are all there. The records cover every project AutomationTool builds from, UnrealBuildTool's
  # included, since UnrealBuildTool is only checked when this finds a change. It prints why if so. With --prepare, the
  # same run records what that build is about to read, as prepare does below when nothing is checked. With --also, a run
  # that finds AutomationTool out of date checks UnrealBuildTool too, and prepares its build from the same evaluation.
  dotnet "$DOTNET_DEPENDS" check Programs/AutomationTool/AutomationTool/AutomationTool.csproj "$BUILD_RECORD_DIR" ../Binaries/DotNET/AutomationTool --prepare -p:Configuration=Development -p:Platform=AnyCPU --also Programs/UnrealBuildTool/UnrealBuildTool.csproj ../Intermediate/Build/DotnetDepends/UnrealBuildTool ../Binaries/DotNET/UnrealBuildTool
  CHECK_RESULT=$?
  if [ $CHECK_RESULT -ne 0 ]; then
    PERFORM_REBUILD=1
    PREPARED=1
  fi
fi

if [ $PERFORM_REBUILD -eq 1 ]; then
  # Record what the build is about to read, before it reads it, so that the next run finds anything that changes
  # meanwhile. AutomationTool is built either way, so a failure is a warning, and the next run builds it again.
  if [ $PREPARED -eq 0 ] && [ -f "$DOTNET_DEPENDS" ]; then
    dotnet "$DOTNET_DEPENDS" prepare Programs/AutomationTool/AutomationTool/AutomationTool.csproj "$BUILD_RECORD_DIR" -p:Configuration=Development -p:Platform=AnyCPU
  fi

  # Everything UnrealBuildTool builds from is among AutomationTool's files, so it only needs checking when AutomationTool is out of date.
  # The check above exits with 1 if it found UnrealBuildTool up to date, and 2 if it found it out of date and prepared its
  # build; anything else leaves UnrealBuildTool to check itself.
  UBT_RESULT=0
  if [ $CHECK_RESULT -eq 2 ]; then
    "$SCRIPT_DIR/BuildUBT.sh" "$MSBuild_Verbosity" PREPARED
    UBT_RESULT=$?
  elif [ $CHECK_RESULT -ne 1 ]; then
    "$SCRIPT_DIR/BuildUBT.sh"
    UBT_RESULT=$?
  fi
  if [ $UBT_RESULT -ne 0 ]; then
    popd >/dev/null || exit 1
    exit 1
  fi

  # The records of the last build would vouch for a build that fails
  rm -rf "${BUILD_RECORD_DIR:?}"

  echo "Building AutomationTool..."
  "$SCRIPT_DIR/DotnetRetry.sh" build Programs/AutomationTool/AutomationTool/AutomationTool.csproj -c Development -p:Platform=AnyCPU -v "$MSBuild_Verbosity"
  if [ $? -ne 0 ]; then
    echo "AutomationTool compilation failed"
    popd >/dev/null || exit 1
    exit 1
  fi

  echo "Publishing AutomationTool..."
  if [ -d ../Binaries/DotNET/AutomationTool ]; then
    rm -f ../Binaries/DotNET/AutomationTool/* > /dev/null 2>&1
  fi
  if [ ! -d ../Binaries/DotNET/AutomationTool ]; then
    mkdir -p ../Binaries/DotNET/AutomationTool >/dev/null
  fi
  "$SCRIPT_DIR/DotnetRetry.sh" publish Programs/AutomationTool/AutomationTool/AutomationTool.csproj -c Development -p:Platform=AnyCPU --output ../Binaries/DotNET/AutomationTool --no-build -v "$MSBuild_Verbosity"
  if [ $? -ne 0 ]; then
    echo "AutomationTool publish failed"
    popd >/dev/null || exit 1
    exit 1
  fi

  # Finish the records with what the build wrote, for the next run to check
  if [ -f "$DOTNET_DEPENDS" ]; then
    dotnet "$DOTNET_DEPENDS" complete Programs/AutomationTool/AutomationTool/AutomationTool.csproj "$BUILD_RECORD_DIR"
  fi
else
  echo "AutomationTool is up to date"
fi

popd >/dev/null
exit 0

