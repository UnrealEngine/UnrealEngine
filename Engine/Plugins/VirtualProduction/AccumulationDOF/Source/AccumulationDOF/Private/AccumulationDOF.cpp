// Copyright Epic Games, Inc. All Rights Reserved.

#include "AccumulationDOF.h"
#include "AccumulationDOFLog.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"

DEFINE_LOG_CATEGORY(LogAccumulationDOF);

#define LOCTEXT_NAMESPACE "FAccumulationDOFModule"


void FAccumulationDOFModule::StartupModule()
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AccumulationDOF"));

	if (Plugin.IsValid())
	{
		FString PluginShaderDirectory = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/AccumulationDOF"), PluginShaderDirectory);
	}
}

void FAccumulationDOFModule::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FAccumulationDOFModule, AccumulationDOF)
