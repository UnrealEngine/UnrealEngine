// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GaussianSplatRenderer.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"

class FNiagaraGaussianSplatRenderer : public IGaussianSplatRenderer
{
public:
	virtual EGaussianSplatRenderer GetType() const override { return EGaussianSplatRenderer::Niagara; }
	virtual int32 GetPriority() const override { return 50; }
	virtual bool IsSupportedOn(EShaderPlatform Platform) const override { return true; }

	virtual void OnComponentRegistered(UGaussianSplatComponent* Component) override;
	virtual void OnComponentUnregistered(UGaussianSplatComponent* Component) override;

private:
	UNiagaraSystem* GetOrLoadViewerSystem();
	FName GetSplatParameterName();

	TStrongObjectPtr<UNiagaraSystem> CachedViewerSystem;
	FName CachedSplatParameterName;

	TMap<FObjectKey, TStrongObjectPtr<UNiagaraComponent>> SpawnedNiagaraComponents;
};
