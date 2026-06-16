// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraLightweightModule.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"

#define LOCTEXT_NAMESPACE "FNiagaraLightweightModule"

void FNiagaraLightweightModule::StartupModule()
{
	const FString PluginShaderDir = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("NiagaraLightweight"))->GetBaseDir(), TEXT("Shaders"));
	AddShaderSourceDirectoryMapping(TEXT("/Plugin/NiagaraLightweight"), PluginShaderDir);
}

void FNiagaraLightweightModule::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FNiagaraLightweightModule, NiagaraLightweight)
