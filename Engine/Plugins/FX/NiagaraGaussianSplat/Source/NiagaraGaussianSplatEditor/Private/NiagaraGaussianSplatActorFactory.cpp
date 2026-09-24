// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatActorFactory.h"

#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceGaussianSplatReader.h"
#include "GaussianSplat.h"
#include "NiagaraGaussianSplatActor.h"
#include "NiagaraGaussianSplatSettings.h"
#include "GaussianSplatComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraGaussianSplatActorFactory)

#define LOCTEXT_NAMESPACE "NiagaraGaussianSplatActorFactory"

UNiagaraGaussianSplatActorFactory::UNiagaraGaussianSplatActorFactory()
{
	DisplayName = LOCTEXT("NiagaraGaussianSplat", "Niagara Gaussian Splat");
	NewActorClass = ANiagaraGaussianSplatActor::StaticClass();
	bUseSurfaceOrientation = true;
}

bool UNiagaraGaussianSplatActorFactory::CanCreateActorFrom(const FAssetData& AssetData, FText& OutErrorMsg)
{
	if (!AssetData.IsValid() || !AssetData.IsInstanceOf(UGaussianSplat::StaticClass()))
	{
		OutErrorMsg = LOCTEXT("NoGaussianAsset", "No valid gaussian asset selected");
		return false;
	}

	if (!GaussianSplat::IsEnabled() && GetNiagaraSystem() == nullptr)
	{
		OutErrorMsg = LOCTEXT("NoViewerAsset", "No valid Niagara System asset in project settings");
		return false;
	}

	return true;
}

void UNiagaraGaussianSplatActorFactory::PostSpawnActor(UObject* InAsset, AActor* InActor)
{
	Super::PostSpawnActor(InAsset, InActor);

	UGaussianSplat* Asset = CastChecked<UGaussianSplat>(InAsset);
	ANiagaraGaussianSplatActor* Actor = CastChecked<ANiagaraGaussianSplatActor>(InActor);

	// Niagara Gaussian Splat
	{
		UGaussianSplatComponent* Component = Actor->NiagaraGaussianSplatComponent;
		Component->Asset = Asset;
	}

	// Niagara System
	{
		UNiagaraComponent* Component = Actor->NiagaraComponent;
		Component->bVisibleInRayTracing = 0;
		Component->CastShadow = 0;
		Component->bCastDynamicShadow = 0;

		Component->SetAsset(GetNiagaraSystem());

		const UNiagaraGaussianSplatSettings* Settings = GetDefault<UNiagaraGaussianSplatSettings>();
		UNiagaraDataInterfaceGaussianSplatReader::SetGaussianSplat(Component, Settings->DefaultViewerSplatParameterName, Asset);

		// Bind the asset to the new component
		Actor->NiagaraGaussianSplatComponent->Asset = Asset;
	}
}

UObject* UNiagaraGaussianSplatActorFactory::GetAssetFromActorInstance(AActor* Instance)
{
	check(Instance->IsA<ANiagaraGaussianSplatActor>());
	ANiagaraGaussianSplatActor* Actor = CastChecked<ANiagaraGaussianSplatActor>(Instance);

	if (GaussianSplat::IsEnabled() && Actor->NiagaraGaussianSplatComponent)
	{
		return Actor->NiagaraGaussianSplatComponent->Asset;
	}

	if (!GaussianSplat::IsEnabled() && Actor->NiagaraComponent)
	{
		return Actor->NiagaraComponent->GetAsset();
	}

	return nullptr;
}

UNiagaraSystem* UNiagaraGaussianSplatActorFactory::GetNiagaraSystem() const
{
	const UNiagaraGaussianSplatSettings* Settings = GetDefault<UNiagaraGaussianSplatSettings>();
	return Cast<UNiagaraSystem>(Settings->DefaultViewerSystem.LoadSynchronous());
}

#undef LOCTEXT_NAMESPACE
