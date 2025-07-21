// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeModule.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

#include "CompositeRenderTargetPool.h"

DEFINE_LOG_CATEGORY(LogComposite);

void FCompositeModule::StartupModule()
{
	AddShaderSourceDirectoryMapping(TEXT("/Plugin/Composite"), FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("Composite"))->GetBaseDir(), TEXT("Shaders")));

	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FCompositeModule::OnEnginePreExit);
}

void FCompositeModule::ShutdownModule()
{
	FCoreDelegates::OnEnginePreExit.RemoveAll(this);
}

void FCompositeModule::OnEnginePreExit()
{
	FCompositeRenderTargetPool::Get().Empty();
}

IMPLEMENT_MODULE( FCompositeModule, Composite )
