// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Starts the process the tests in this folder share: what a shader compile job manager needs, without Engine or an RHI.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Shader.h"
#include "ShaderCompileJobManager.h"
#include "ShaderCore.h"
#include "ShaderGenerationUtil.h"
#include "ShaderParameterMetadata.h"
#include "ShaderPlatformConfig.h"
#include "TestRunner.h"

#include <catch2/catch_test_macros.hpp>
#define UE_MAINLOOP_PROJECT_STEPS 0
#include "MainLoopSteps.inl"

namespace UE::MaterialBuild::Tests
{

static TOptional<MainLoop::FContext> GContext;
static TOptional<MainLoop::FLoop> GLoop;

} // namespace UE::MaterialBuild::Tests

// Jobs compile in process, unattended keeps a failed compile from prompting, and a memory-only cache keeps the global
// shader map from coming out of a shared one. The -DDC graph has no other node; -DDC-ForceMemoryCache is only a fallback
// for when no graph can be built, so the default graph with its local and shared caches would still be used. The arguments
// after --extra-args come last: a test that needs other settings at startup runs another test in a process with them.
GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::MainLoop;
	using namespace UE::MaterialBuild::Tests;

	// Not set with --no-global-setup.
	const TCHAR* ExtraArguments = FCommandLine::IsInitialized() ? FCommandLine::Get() : TEXT("");
	GContext.Emplace(FString(TEXT("-unattended -noshaderworker -DDC=(Memory(Type=Memory)) ")) + ExtraArguments);
	GLoop.Emplace(*GContext);
	GLoop->Add(GetProcessSteps());
	GLoop->Add(GetCoreSteps());
	GLoop->Add(GetCoreUObjectSteps());
	GLoop->Require({ Steps::Config, Steps::Threads, Steps::ConsoleVariables, Steps::UObjectRegistration });
	verify(GLoop->Init());

	// What RHIInit and the engine do before the first shader compiles.
	FGenericDataDrivenShaderPlatformInfo::Initialize();
	FShaderPlatformConfig::Initialize();
	if (!AllShaderSourceDirectoryMappings().Contains("/Engine"))
	{
		AddShaderSourceDirectoryMapping("/Engine", FPlatformProcess::ShaderDir());
	}
	const FString AutogenDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / "ShaderAutogen");
	IFileManager::Get().MakeDirectory(*AutogenDirectory, true);
	AddShaderSourceDirectoryMapping("/ShaderAutogen", AutogenDirectory);
	// The engine shaders include the view uniform buffers.
	FModuleManager::Get().LoadModuleChecked("RenderScene");
	FShaderParametersMetadataRegistration::CommitAll();
	FShaderTypeRegistration::CommitAll();
	FShaderParametersMetadata::InitializeAllUniformBufferStructs();
	GShaderCompilerStats = new FShaderCompilerStats();
	InitializeShaderHashCache();
	// Shader type initialization caches the generated header.
	FShaderCompileUtilities::GenerateBrdfHeaders(SP_PCD3D_SM6);
	InitializeShaderTypes();
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::ShaderTypesReady);
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::MaterialBuild::Tests;

	delete GShaderCompilerStats;
	GShaderCompilerStats = nullptr;
	GLoop.Reset();
	GContext.Reset();
}

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
