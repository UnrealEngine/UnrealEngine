// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatRenderer.h"

#include "Engine/World.h"
#include "GaussianSplatComponent.h"
#include "NiagaraComponent.h"
#include "NiagaraGaussianSplatSettings.h"
#include "NiagaraSystem.h"
#include "NiagaraDataInterfaceGaussianSplatReader.h"

UNiagaraSystem* FNiagaraGaussianSplatRenderer::GetOrLoadViewerSystem()
{
	if (CachedViewerSystem.IsValid())
	{
		return CachedViewerSystem.Get();
	}
	const UNiagaraGaussianSplatSettings* Settings = GetDefault<UNiagaraGaussianSplatSettings>();
	CachedViewerSystem.Reset(Cast<UNiagaraSystem>(Settings->DefaultViewerSystem.LoadSynchronous()));
	return CachedViewerSystem.Get();
}

FName FNiagaraGaussianSplatRenderer::GetSplatParameterName()
{
	if (CachedSplatParameterName.IsNone())
	{
		CachedSplatParameterName = GetDefault<UNiagaraGaussianSplatSettings>()->DefaultViewerSplatParameterName;
	}
	return CachedSplatParameterName;
}

void FNiagaraGaussianSplatRenderer::OnComponentRegistered(UGaussianSplatComponent* Component)
{
	if (!IsValid(Component) || !Component->HasValidSplatData())
	{
		return;
	}

	UWorld* World = Component->GetWorld();
	if (!IsValid(World))
	{
		return;
	}

	UNiagaraSystem* ViewerSystem = GetOrLoadViewerSystem();
	if (!ViewerSystem)
	{
		return;
	}

	AActor* Owner = Component->GetOwner();
	UObject* Outer = Owner ? static_cast<UObject*>(Owner) : static_cast<UObject*>(Component);
	UNiagaraComponent* NiagaraComponent = NewObject<UNiagaraComponent>(Outer, NAME_None, RF_Transient);
	NiagaraComponent->bVisibleInRayTracing = 0;
	NiagaraComponent->CastShadow = 0;
	NiagaraComponent->bCastDynamicShadow = 0;

	NiagaraComponent->SetAsset(ViewerSystem);
	NiagaraComponent->SetupAttachment(Component);
	NiagaraComponent->RegisterComponentWithWorld(World);

	UNiagaraDataInterfaceGaussianSplatReader::SetGaussianSplat(NiagaraComponent, GetSplatParameterName(), Component->Asset);

	NiagaraComponent->Activate();

	SpawnedNiagaraComponents.Add(FObjectKey(Component), TStrongObjectPtr<UNiagaraComponent>(NiagaraComponent));
}

void FNiagaraGaussianSplatRenderer::OnComponentUnregistered(UGaussianSplatComponent* Component)
{
	TStrongObjectPtr<UNiagaraComponent> Existing;
	if (SpawnedNiagaraComponents.RemoveAndCopyValue(FObjectKey(Component), Existing) && Existing.IsValid())
	{
		Existing->Deactivate();
		Existing->DestroyComponent();
	}
}
