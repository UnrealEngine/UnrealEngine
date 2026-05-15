// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatModule.h"
#include "GaussianSplat.h"
#include "GaussianSplatComponent.h"
#include "GaussianSplatRenderResource.h"

#include "HAL/IConsoleManager.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "FGaussianSplatModule"

static TAutoConsoleVariable<int32> CVarGaussianSplat(
	TEXT("r.GaussianSplat"),
	1,
	TEXT("Enables Gaussian Splats (default = 1)"),
	ECVF_RenderThreadSafe);

namespace GaussianSplat
{
	bool IsEnabled()
	{
		return CVarGaussianSplat.GetValueOnAnyThread() != 0;
	}
}

void FGaussianSplatModule::StartupModule()
{
	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GaussianSplat.Renderer")))
	{
		CVar->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			for (TObjectIterator<UGaussianSplatComponent> It; It; ++It)
			{
				if (UGaussianSplatComponent* C = *It; IsValid(C) && C->IsRegistered())
				{
					C->RebindRenderer();
				}
			}
		}));
	}
}

void FGaussianSplatModule::ShutdownModule()
{
	FGaussianSplatRenderResource::ReleaseEmptyResource();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FGaussianSplatModule, GaussianSplat)
