// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatSceneViewExtensionModule.h"

#include "GaussianSplatRenderer.h"
#include "GaussianSplatSceneViewExtensionRenderer.h"

static TUniquePtr<FGaussianSplatSceneViewExtensionRenderer> GSceneViewExtensionRenderer;

void FGaussianSplatSceneViewExtensionModule::StartupModule()
{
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
}

IMPLEMENT_MODULE(FGaussianSplatSceneViewExtensionModule, GaussianSplatSceneViewExtension)
