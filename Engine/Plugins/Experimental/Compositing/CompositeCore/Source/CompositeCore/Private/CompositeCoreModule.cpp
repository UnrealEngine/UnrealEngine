// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeCoreModule.h"

#include "Interfaces/IPluginManager.h"
#include "HDRHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

DEFINE_LOG_CATEGORY(LogCompositeCore);

#define LOCTEXT_NAMESPACE "CompositeCore"

void FCompositeCoreModule::StartupModule()
{
	AddShaderSourceDirectoryMapping(TEXT("/Plugin/CompositeCore"), FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("CompositeCore"))->GetBaseDir(), TEXT("Shaders")));

	if (IsHDREnabled())
	{
		UE_LOG(LogCompositeCore, Warning, TEXT("Composite pipeline disabled: HDR mode is not currently supported."));
	}
}

void FCompositeCoreModule::ShutdownModule()
{
}

IMPLEMENT_MODULE( FCompositeCoreModule, CompositeCore )

#undef LOCTEXT_NAMESPACE
