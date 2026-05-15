// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ActorFactories/ActorFactory.h"

#include "NiagaraGaussianSplatActorFactory.generated.h"

class UNiagaraSystem;

UCLASS(config = Editor, collapsecategories, hidecategories = Object)
class UNiagaraGaussianSplatActorFactory : public UActorFactory
{
	GENERATED_BODY()

public:
	UNiagaraGaussianSplatActorFactory();

	// BEGIN: UActorFactory Impl
	virtual bool CanCreateActorFrom(const FAssetData& AssetData, FText& OutErrorMsg) override;
	virtual void PostSpawnActor(UObject* Asset, AActor* NewActor) override;
	virtual UObject* GetAssetFromActorInstance(AActor* Instance) override;
	// END: UActorFactory Impl

private:
	UNiagaraSystem* GetNiagaraSystem() const;
};
