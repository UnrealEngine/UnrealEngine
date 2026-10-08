// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatModule.h"

#include "NiagaraGaussianSplatRenderer.h"
#include "GaussianSplatRenderer.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"

#define LOCTEXT_NAMESPACE "FNiagaraGaussianSplatModule"

static TUniquePtr<FNiagaraGaussianSplatRenderer> GNiagaraRenderer;

void FNiagaraGaussianSplatModule::StartupModule()
{
	FString PluginShaderDir = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("NiagaraGaussianSplat"))->GetBaseDir(), TEXT("Shaders"));
	AddShaderSourceDirectoryMapping(TEXT("/Plugin/NiagaraGaussianSplat"), PluginShaderDir);
	AddShaderSourceSharedVirtualDirectory(TEXT("/Plugin/NiagaraGaussianSplat/Shared/"));

	GNiagaraRenderer = MakeUnique<FNiagaraGaussianSplatRenderer>();
	FGaussianSplatRendererRegistry::Get().Register(GNiagaraRenderer.Get());
}

void FNiagaraGaussianSplatModule::ShutdownModule()
{
	if (GNiagaraRenderer.IsValid())
	{
		FGaussianSplatRendererRegistry::Get().Unregister(GNiagaraRenderer.Get());
		GNiagaraRenderer.Reset();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FNiagaraGaussianSplatModule, NiagaraGaussianSplat)
