#!/bin/sh
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
# This script gets can be used to build and clean individual projects using UnrealBuildTool

# Serialize builds for this engine by locking this script, which cleanup never deletes.
BuildScriptPath="$(cd "$(dirname "$0")" && pwd -P)/$(basename "$0")"
# Skip locking only when this process tree already holds this engine's lock, so nested calls don't deadlock.
case "|$UE_BUILD_SH_LOCKS_HELD|" in
	*"|$BuildScriptPath|"*) ;;
	*)
		# Probe status: 0 = free, 75 = held by another Build.sh, anything else = the lock is unusable.
		BuildLockTool=""
		BuildLockStatus=1
		if command -v flock >/dev/null 2>&1; then
			BuildLockTool=flock
			flock -n -E 75 "$BuildScriptPath" true 2>/dev/null
			BuildLockStatus=$?
		elif command -v lockf >/dev/null 2>&1; then
			BuildLockTool=lockf
			# Every lockf call needs -k: without it lockf deletes the locked file, which is this script.
			lockf -k -t 0 "$BuildScriptPath" true 2>/dev/null
			BuildLockStatus=$?
		fi
		if [ -z "$BuildLockTool" ]; then
			echo "Warning: neither flock nor lockf is available; Build.sh will not wait for other Build.sh runs."
		elif [ $BuildLockStatus -ne 0 ] && [ $BuildLockStatus -ne 75 ]; then
			echo "Warning: $BuildLockTool cannot lock $BuildScriptPath; Build.sh will not wait for other Build.sh runs."
		else
			if [ $BuildLockStatus -eq 75 ]; then
				echo "Build.sh is already running for this engine, waiting for it to finish..."
			fi
			export UE_BUILD_SH_LOCKS_HELD="${UE_BUILD_SH_LOCKS_HELD:+$UE_BUILD_SH_LOCKS_HELD|}$BuildScriptPath"
			if [ "$BuildLockTool" = flock ]; then
				# -o keeps processes left running by the build, such as dotnet build servers, from holding the lock.
				exec flock -o "$BuildScriptPath" /bin/sh "$BuildScriptPath" "$@"
			fi
			exec lockf -k "$BuildScriptPath" /bin/sh "$BuildScriptPath" "$@"
		fi
		;;
esac

cd "`dirname "$0"`/../../../.."

# Setup Environment for DotNET
source Engine/Build/BatchFiles/Mac/SetupEnvironment.sh -dotnet Engine/Build/BatchFiles/Mac

# Skip UBT and SCW compile step if this is an installed build.
if [ ! -f Engine/Build/InstalledBuild.txt ]; then
	# Update UBT before running it or building ShaderCompileWorker.
	BuildUBTMode=""
	for i in "$@" ; do
		if [[ $i == "-buildubt" ]] ; then
			BuildUBTMode="FORCE"
		fi
	done
	if ! Engine/Build/BatchFiles/BuildUBT.sh quiet "$BuildUBTMode"; then
		echo "Failed to build the build tool (UnrealBuildTool)"
		exit 1
	fi

	for i in "$@" ; do
	# build SCW if specified
	if [[ $i == "-buildscw" ]] ; then
		echo Building ShaderCompileWorker...
		dotnet Engine/Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll ShaderCompileWorker Mac Development
		break
	fi
	done
fi

echo Running dotnet Engine/Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll "$@"
dotnet Engine/Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll "$@"

ExitCode=$?
if [ $ExitCode -eq 254 ] || [ $ExitCode -eq 255 ] || [ $ExitCode -eq 2 ]; then
	exit 0
else
	exit $ExitCode
fi
