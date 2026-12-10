// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::Shaders::Private
{

/** Where the ShaderCompileWorker executables are, as absolute paths: compile threads launch them, and the current directory can change under a thread. */
struct FWorkerExecutablePaths
{
	/** The engine's worker, or the launch directory's when that one is asked for and exists. */
	FString Default;

	/** The project-specific worker. Empty if there is none, or if the launch directory's takes its place. */
	FString Project;
};

/**
 * Finds the worker executables.
 *
 * @param LaunchDir The directory the process was started from, to prefer the worker found there or in the engine binaries
 *                  directory three levels above it. Null to leave the launch directory out.
 */
FWorkerExecutablePaths FindWorkerExecutablePaths(const FString& EngineDir, const FString& ProjectDir, const FString* LaunchDir);

/** Whether a file is under a directory without being under the engine directory, which can itself be inside that directory. */
bool IsUnderDirectoryOutsideEngine(const FString& File, const FString& Directory, const FString& EngineDir);

} // namespace UE::Shaders::Private
