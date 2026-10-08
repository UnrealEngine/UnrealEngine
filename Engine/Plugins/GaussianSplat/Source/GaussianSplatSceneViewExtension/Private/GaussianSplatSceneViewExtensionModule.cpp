// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatSceneViewExtensionModule.h"

#include "GaussianSplatInverseToneCurveLUTCache.h"
#include "GaussianSplatRenderer.h"
#include "GaussianSplatSceneViewExtensionRenderer.h"
#include "HAL/IConsoleManager.h"

static TUniquePtr<FGaussianSplatSceneViewExtensionRenderer> GSceneViewExtensionRenderer;

FGaussianSplatSceneViewExtensionModule::~FGaussianSplatSceneViewExtensionModule() = default;

namespace GaussianSplatSceneViewExtensionModulePrivate
{
	static void ForciblySetCVars()
	{
		if (IConsoleVariable* ClusterCulling = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GaussianSplat.ClusterCulling")))
		{
			ClusterCulling->Set(1, ECVF_SetByCode);
		}

		if (IConsoleVariable* GPUDrivenPipeline = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GaussianSplat.GPUDrivenPipeline")))
		{
			GPUDrivenPipeline->Set(1, ECVF_SetByCode);
		}

		if (IConsoleVariable* HardwareRasterization = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GaussianSplat.HardwareRasterization")))
		{
			HardwareRasterization->Set(1, ECVF_SetByCode);
		}
	}
}

void FGaussianSplatSceneViewExtensionModule::StartupModule()
{
	GaussianSplatSceneViewExtensionModulePrivate::ForciblySetCVars();

	InverseToneCurveLUTCache = MakeShared<GaussianSplat::FInverseToneCurveLUTCache, ESPMode::ThreadSafe>();

	GSceneViewExtensionRenderer = MakeUnique<FGaussianSplatSceneViewExtensionRenderer>();
	FGaussianSplatRendererRegistry::Get().Register(GSceneViewExtensionRenderer.Get());
}

void FGaussianSplatSceneViewExtensionModule::ShutdownModule()
{
	if (GSceneViewExtensionRenderer.IsValid())
	{
		FGaussianSplatRendererRegistry::Get().Unregister(GSceneViewExtensionRenderer.Get());
		GSceneViewExtensionRenderer.Reset();
	}

	InverseToneCurveLUTCache.Reset();
}

FRHITexture* FGaussianSplatSceneViewExtensionModule::GetInverseToneCurveLUTRHI_RenderThread(bool bInvertExpandGamut)
{
	return InverseToneCurveLUTCache ? InverseToneCurveLUTCache->GetRHI_RenderThread(bInvertExpandGamut) : nullptr;
}

IMPLEMENT_MODULE(FGaussianSplatSceneViewExtensionModule, GaussianSplatSceneViewExtension)
