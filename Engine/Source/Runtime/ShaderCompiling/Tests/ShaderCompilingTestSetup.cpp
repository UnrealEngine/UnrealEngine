// Copyright Epic Games, Inc. All Rights Reserved.

// Starts the process the tests in this folder share: what a shader compile job manager needs, without Engine or an RHI.

#if WITH_LOW_LEVEL_TESTS

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Optional.h"
#include "Shader.h"
#include "ShaderCompileJobManager.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadata.h"
#include "TestRunner.h"

#include <catch2/catch_test_macros.hpp>
#define UE_MAINLOOP_PROJECT_STEPS 0
#include "MainLoopSteps.inl"

namespace UE::ShaderCompilingTests
{

static TOptional<MainLoop::FContext> GContext;
static TOptional<MainLoop::FLoop> GLoop;

} // namespace UE::ShaderCompilingTests

// Jobs compile in process unless a test launches workers, and unattended keeps a failed compile from prompting.
GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::MainLoop;
	using namespace UE::ShaderCompilingTests;

	GContext.Emplace(TEXTVIEW("-unattended -noshaderworker"));
	GLoop.Emplace(*GContext);
	GLoop->Add(GetProcessSteps());
	GLoop->Add(GetCoreSteps());
	GLoop->Add(GetCoreUObjectSteps());
	GLoop->Require({ Steps::Config, Steps::Threads, Steps::ConsoleVariables, Steps::UObjectRegistration });
	verify(GLoop->Init());

	// What RHIInit and the engine do before the first shader compiles.
	FGenericDataDrivenShaderPlatformInfo::Initialize();
	if (!AllShaderSourceDirectoryMappings().Contains("/Engine"))
	{
		AddShaderSourceDirectoryMapping("/Engine", FPlatformProcess::ShaderDir());
	}
	FShaderParametersMetadataRegistration::CommitAll();
	FShaderTypeRegistration::CommitAll();
	FShaderParametersMetadata::InitializeAllUniformBufferStructs();
	GShaderCompilerStats = new FShaderCompilerStats();
	InitializeShaderHashCache();
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::ShaderCompilingTests;

	delete GShaderCompilerStats;
	GShaderCompilerStats = nullptr;
	GLoop.Reset();
	GContext.Reset();
}

#endif // WITH_LOW_LEVEL_TESTS
