// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatModule.h"

#include "NiagaraGaussianSplatRenderer.h"
#include "NiagaraSplatRendererProperties.h"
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

	// Configure property bindings now or defer if Niagara is not yet loaded
	if (FModuleManager::Get().IsModuleLoaded(TEXT("Niagara")))
	{
		UNiagaraSplatRendererProperties::InitCDOPropertiesAfterModuleStartup();
	}
	else
	{
		ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda(
			[](FName ModuleName, EModuleChangeReason ChangeReason)
			{
				if (ModuleName == TEXT("Niagara") && ChangeReason == EModuleChangeReason::ModuleLoaded)
				{
					UNiagaraSplatRendererProperties::InitCDOPropertiesAfterModuleStartup();
				}
			}
		);
	}
}

void FNiagaraGaussianSplatModule::ShutdownModule()
{
	if (ModulesChangedHandle.IsValid())
	{
		FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
		ModulesChangedHandle.Reset();
	}

	if (GNiagaraRenderer.IsValid())
	{
		FGaussianSplatRendererRegistry::Get().Unregister(GNiagaraRenderer.Get());
		GNiagaraRenderer.Reset();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FNiagaraGaussianSplatModule, NiagaraGaussianSplat)
