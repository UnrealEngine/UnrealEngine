// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIShaderPlatform.h"

#include "GaussianSplatRenderer.generated.h"

class UGaussianSplatComponent;

#define UE_API GAUSSIANSPLAT_API

UENUM()
enum class EGaussianSplatRenderer : int32
{
	Default            = -1 UMETA(DisplayName = "Default (Auto)"),
	SceneViewExtension = 0  UMETA(DisplayName = "Scene View Extension"),
	Niagara            = 1  UMETA(DisplayName = "Niagara"),
};

class IGaussianSplatRenderer
{
public:
	virtual ~IGaussianSplatRenderer() = default;

	virtual EGaussianSplatRenderer GetType() const = 0;

	// Priority declaration when multiple renderers are supported on the same platform.
	virtual int32 GetPriority() const = 0;

	virtual bool IsSupportedOn(EShaderPlatform Platform) const = 0;
	virtual void OnComponentRegistered(UGaussianSplatComponent* Component) = 0;
	virtual void OnComponentUnregistered(UGaussianSplatComponent* Component) = 0;
};

class FGaussianSplatRendererRegistry
{
public:
	UE_API static FGaussianSplatRendererRegistry& Get();

	UE_API void Register(IGaussianSplatRenderer* Renderer);
	UE_API void Unregister(IGaussianSplatRenderer* Renderer);

	UE_API IGaussianSplatRenderer* SelectRenderer(EShaderPlatform Platform) const;
	UE_API IGaussianSplatRenderer* FindByType(EGaussianSplatRenderer Type) const;
	UE_API TConstArrayView<IGaussianSplatRenderer*> GetRegisteredRenderers() const;

private:
	FGaussianSplatRendererRegistry() = default;

	TArray<IGaussianSplatRenderer*> Renderers;
};

#undef UE_API
