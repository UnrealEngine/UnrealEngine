// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GaussianSplatRenderer.h"

class FGaussianSplatSceneViewExtensionRenderer : public IGaussianSplatRenderer
{
public:
	virtual EGaussianSplatRenderer GetType() const override { return EGaussianSplatRenderer::SceneViewExtension; }
	virtual int32 GetPriority() const override { return 100; }
	virtual bool IsSupportedOn(EShaderPlatform Platform) const override;

	virtual void OnComponentRegistered(UGaussianSplatComponent* Component) override;
	virtual void OnComponentUnregistered(UGaussianSplatComponent* Component) override;
};
