// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatSceneViewExtensionRenderer.h"

#include "GaussianSplatComponent.h"
#include "GaussianSplatSubsystem.h"
#include "GaussianSplatViewExtension.h"

#include "Engine/World.h"
#include "DataDrivenShaderPlatformInfo.h"

bool FGaussianSplatSceneViewExtensionRenderer::IsSupportedOn(EShaderPlatform Platform) const
{
	return GetMaxSupportedFeatureLevel(Platform) >= ERHIFeatureLevel::ES3_1;
}

namespace
{
	FGaussianSplatViewExtension* GetViewExtension(UGaussianSplatComponent* Component)
	{
		if (!IsValid(Component))
		{
			return nullptr;
		}
		UGaussianSplatSubsystem* Subsystem = UWorld::GetSubsystem<UGaussianSplatSubsystem>(Component->GetWorld());
		return (IsValid(Subsystem) && Subsystem->SceneViewExtension.IsValid()) ? Subsystem->SceneViewExtension.Get() : nullptr;
	}
}

void FGaussianSplatSceneViewExtensionRenderer::OnComponentRegistered(UGaussianSplatComponent* Component)
{
	if (FGaussianSplatViewExtension* Extension = GetViewExtension(Component))
	{
		Extension->RegisterComponent(Component);
	}
}

void FGaussianSplatSceneViewExtensionRenderer::OnComponentUnregistered(UGaussianSplatComponent* Component)
{
	if (FGaussianSplatViewExtension* Extension = GetViewExtension(Component))
	{
		Extension->UnregisterComponent(Component);
	}
}
