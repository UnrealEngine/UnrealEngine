// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Components/PrimitiveComponent.h"
#include "NiagaraSystem.h"
#include "Engine/TextureRenderTarget2D.h"
#include "FFTOceanPatchActor.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;
class AWaterBody;
class AWaterZone;

UCLASS(BlueprintType, HideCategories = (Physics, Replication, Input, Collision))
class WATERADVANCED_API AFFTOceanPatchActor : public AActor
{
	GENERATED_UCLASS_BODY()

public:
	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Ocean")
	TObjectPtr <class UNiagaraSystem> NiagaraOceanSimulation;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Ocean")
	TObjectPtr<UNiagaraComponent> FFTOceanSystem;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Ocean")
	TObjectPtr<UTextureRenderTarget2D> OceanNormalRT;

	virtual void PostLoad() override;

	void Initialize(UWorld *InWorld);
	bool IsInitialized() { return bIsInitialized; }

private:
	bool bIsInitialized;
};