// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Shaders: the shader types of the linked modules, the cooked shader code libraries and the cooked global shader
// map. After these a render command finds its shaders with TShaderMapRef. Nothing is compiled.
//
// Included after MainLoopRenderSteps.inl by the main cpp of a host whose module also depends on EngineCore. The
// host adds GetShaderSteps() together with GetRenderSteps() and requires Steps::GlobalShaders.

#pragma once

#include "GlobalShader.h"
#include "GlobalShaderCache.h"
#include "MainLoop.h"
#include "MainLoopStepIds.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "Shader.h"
#include "ShaderCodeLibrary.h"
#include "ShaderCore.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterMetadata.h"

namespace UE::MainLoop
{

static void CommitShaderParametersMetadataStep(FContext&)
{
	FShaderParametersMetadataRegistration::CommitAll();
}

static void CommitShaderTypesStep(FContext&)
{
	FShaderTypeRegistration::CommitAll();
}

static void InitUniformBufferStructsStep(FContext&)
{
	FShaderParametersMetadata::InitializeAllUniformBufferStructs();
}

static void InitRenderUtilsStep(FContext&)
{
	RenderUtilsInit();
}

// The global library, then the project's, which holds the shaders of its cooked materials. A project that cooks no
// materials has no library of its own, and opening it then does nothing. Neither opens when the code library is off.
static void InitShaderCodeLibraryStep(FContext&)
{
	FShaderCodeLibrary::InitForRuntime(GMaxRHIShaderPlatform);
	FShaderCodeLibrary::OpenLibrary(FApp::GetProjectName(), FPaths::ProjectContentDir());
}

static void ExitShaderCodeLibraryStep(FContext&)
{
	FShaderCodeLibrary::Shutdown();
}

// The map exists but stays empty when nothing renders, as in the engine.
static void LoadGlobalShadersStep(FContext& Context)
{
	const EShaderPlatform Platform = GMaxRHIShaderPlatform;
	GGlobalShaderMap[Platform] = new FGlobalShaderMap(Platform);
	if (!FApp::CanEverRender())
	{
		return;
	}

	if (!TryLoadCookedGlobalShaderMap(Platform))
	{
		UE_LOGF(LogShaders, Error, "The global shader cache file '%ls' is missing. Cook the content for this build.", *GetGlobalShaderCacheFilename(Platform));
		Context.RequestExit(TEXT("Missing global shader cache"), 1);
		return;
	}
	VerifyCookedGlobalShaders(Platform, GGlobalShaderMap[Platform]->GetFirstSection()->GetPermutationFlags());

	if (!GRHISupportsMultithreadedShaderCreation)
	{
		ENQUEUE_RENDER_COMMAND(CreateRecursiveShaders)([](FRHICommandListImmediate&)
		{
			CreateRecursiveShaders();
		});
	}
}

static void ExitGlobalShadersStep(FContext&)
{
	ShutdownGlobalShaderMap();
}

// The shader types commit before the RHI starts and the global shaders load before it finishes its init, which
// uses them on some platforms. On exit the map releases its shaders before the code library and the RHI go.
static const FStep GShaderSteps[] =
{
	{ .Id = Steps::ShaderParametersMetadata, .Function = CommitShaderParametersMetadataStep, .Before = { Steps::DynamicRHI } },
	{ .Id = Steps::ShaderTypes, .Function = CommitShaderTypesStep, .After = { Steps::ShaderParametersMetadata }, .Before = { Steps::DynamicRHI } },
	{ .Id = Steps::UniformBufferStructs, .Function = InitUniformBufferStructsStep, .Requires = { Steps::ShaderParametersMetadata }, .After = { Steps::ShaderTypes }, .Before = { Steps::DynamicRHI } },
	{ .Id = Steps::RenderUtils, .Function = InitRenderUtilsStep, .Requires = { Steps::PipelineStateCache } },
	{ .Id = Steps::ShaderCodeLibrary, .Function = InitShaderCodeLibraryStep, .Requires = { Steps::DynamicRHI }, .After = { Steps::RenderUtils } },
	{ .Id = Steps::GlobalShaders, .Function = LoadGlobalShadersStep, .Requires = { Steps::ShaderTypes, Steps::UniformBufferStructs, Steps::RenderUtils, Steps::ShaderCodeLibrary }, .Before = { Steps::DynamicRHIPostInit } },

	{ .Id = Steps::GlobalShaders, .Phase = EPhase::Exit, .Function = ExitGlobalShadersStep, .After = { Steps::RenderingThread }, .Before = { Steps::ShaderCodeLibrary } },
	{ .Id = Steps::ShaderCodeLibrary, .Phase = EPhase::Exit, .Function = ExitShaderCodeLibraryStep, .Before = { Steps::DynamicRHI, Steps::IoDispatcher } },
};

static TConstArrayView<FStep> GetShaderSteps()
{
	return GShaderSteps;
}

} // namespace UE::MainLoop
