// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Shader compiling: what has to be up before a global shader compiles. Needs neither Engine nor an RHI.
//
// Included after MainLoopShaderSteps.inl by the main cpp of a host whose module also depends on ShaderCompiling. The
// host adds GetShaderCompileSteps() together with GetShaderSteps() and requires Steps::ShaderCompiling.
// GetGlobalShaderCompileJobManagerSteps() is the manager of a host without Engine.

#pragma once

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShaderCompileJobManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "MainLoop.h"
#include "MainLoopStepIds.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Paths.h"
#include "ShaderCompileJobManager.h"
#include "ShaderCore.h"
#include "ShaderPlatformConfig.h"

namespace UE::MainLoop
{

static void InitShaderPlatformInfoStep(FContext&)
{
	FGenericDataDrivenShaderPlatformInfo::Initialize();
}

static void InitShaderPlatformConfigStep(FContext&)
{
	FShaderPlatformConfig::Initialize();
}

static void AddShaderSourceDirectoriesStep(FContext&)
{
	AddShaderSourceDirectoryMapping("/Engine", FPlatformProcess::ShaderDir());
	const FString ProjectDirectory = FPaths::ProjectDir() / "Shaders";
	if (FPaths::DirectoryExists(ProjectDirectory))
	{
		AddShaderSourceDirectoryMapping("/Project", ProjectDirectory);
	}
}

static void AddShaderAutogenDirectoryStep(FContext&)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / "ShaderAutogen");
	if (!IFileManager::Get().MakeDirectory(*Directory, true))
	{
		UE_LOGF(LogShaders, Fatal, "Failed to create the shader autogen directory '%ls'.", *Directory);
	}
	AddShaderSourceDirectoryMapping("/ShaderAutogen", Directory);
}

static void CreateShaderCompilerStatsStep(FContext&)
{
	GShaderCompilerStats = new FShaderCompilerStats();
}

static void DestroyShaderCompilerStatsStep(FContext&)
{
	delete GShaderCompilerStats;
	GShaderCompilerStats = nullptr;
}

static void InitShaderHashCacheStep(FContext&)
{
	InitializeShaderHashCache();
}

static void InitShaderTypesStep(FContext&)
{
	InitializeShaderTypes();
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::ShaderTypesReady);
}

// The manager is GShaderCompileJobManager while it lives.
static void CreateShaderCompileJobManagerStep(FContext&)
{
	new FGlobalShaderCompileJobManager();
}

static void DestroyShaderCompileJobManagerStep(FContext&)
{
	delete GShaderCompileJobManager;
}

// The host adds the row of Steps::ShaderCompileJobManager: the manager it compiles with.
static const FStep GShaderCompileSteps[] =
{
	{ .Id = Steps::ShaderPlatformInfo, .Function = InitShaderPlatformInfoStep, .Requires = { Steps::Config } },
	{ .Id = Steps::ShaderPlatformConfig, .Function = InitShaderPlatformConfigStep, .Requires = { Steps::ShaderPlatformInfo, Steps::ConsoleVariables } },
	{ .Id = Steps::ShaderSourceDirectories, .Function = AddShaderSourceDirectoriesStep, .Requires = { Steps::FileSystem }, .After = { Steps::Project } },
	{ .Id = Steps::ShaderAutogenDirectory, .Function = AddShaderAutogenDirectoryStep, .Requires = { Steps::FileSystem }, .After = { Steps::Project } },
	{ .Id = Steps::ShaderCompilerStats, .Function = CreateShaderCompilerStatsStep, .Requires = { Steps::Config } },
	{ .Id = Steps::ShaderHashCache, .Function = InitShaderHashCacheStep, .Requires = { Steps::ShaderSourceDirectories, Steps::ShaderAutogenDirectory, Steps::ShaderPlatformInfo, Steps::Threads }, .After = { Steps::UObjectRegistration } },
	{ .Id = Steps::ShaderTypesInit, .Function = InitShaderTypesStep, .Requires = { Steps::ShaderTypes, Steps::UniformBufferStructs, Steps::ShaderHashCache, Steps::ShaderPlatformConfig } },
	{ .Id = Steps::ShaderCompiling, .Requires = { Steps::ShaderTypesInit, Steps::ShaderCompileJobManager } },

	{ .Id = Steps::ShaderCompilerStats, .Phase = EPhase::Exit, .Function = DestroyShaderCompilerStatsStep },
};

static TConstArrayView<FStep> GetShaderCompileSteps()
{
	return GShaderCompileSteps;
}

// The manager of a host without Engine. On exit it stops its threads while the task graph is still up.
static const FStep GGlobalShaderCompileJobManagerSteps[] =
{
	{ .Id = Steps::ShaderCompileJobManager, .Function = CreateShaderCompileJobManagerStep, .Requires = { Steps::ConsoleVariables, Steps::Threads, Steps::ShaderCompilerStats, Steps::ShaderHashCache } },
	{ .Id = Steps::ShaderCompileJobManager, .Phase = EPhase::Exit, .Function = DestroyShaderCompileJobManagerStep, .Before = { Steps::ShaderCompilerStats, Steps::TaskGraph, Steps::ThreadPools } },
};

static TConstArrayView<FStep> GetGlobalShaderCompileJobManagerSteps()
{
	return GGlobalShaderCompileJobManagerSteps;
}

} // namespace UE::MainLoop
