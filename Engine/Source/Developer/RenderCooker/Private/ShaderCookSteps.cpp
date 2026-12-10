// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Brings shader compiling to a cook process that links RenderCooker without Engine, which has its own shader steps.

#if !WITH_ENGINE

#include "MainLoopContext.h"
#include "Modules/ModuleManager.h"

#include "MainLoopShaderSteps.inl"
#include "MainLoopShaderCompileSteps.inl"

static void AddShaderCookSteps(UE::MainLoop::FContext& Context)
{
	using namespace UE::MainLoop;

	// The engine shaders include the view uniform buffers.
	FModuleManager::Get().LoadModuleChecked("RenderScene");

	FLoop& Loop = Context.GetLoop();
	Loop.Add(GetShaderSteps());
	Loop.Add(GetShaderCompileSteps());
	Loop.Add(GetGlobalShaderCompileJobManagerSteps());
	Loop.Require({ Steps::ShaderCompiling });
}

// One registered step instead of the rows themselves: a registered row takes part without being required, and the rows
// that need an RHI must stay out.
static UE::MainLoop::FAutoStep GAddShaderCookSteps({ .Id = "AddShaderCookSteps", .Function = AddShaderCookSteps, .Before = { UE::MainLoop::Steps::Config } }, nullptr);

#endif // !WITH_ENGINE
