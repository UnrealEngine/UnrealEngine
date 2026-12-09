// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "GridSampleGrassInteractorComponent.generated.h"

/** Attach to actors that should bend grass. Position and velocity are collected once per frame. */
UCLASS(MinimalAPI, ClassGroup = Rendering, meta = (BlueprintSpawnableComponent))
class UGridSampleGrassInteractorComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UGridSampleGrassInteractorComponent();

	/** Bend influence radius in cm. */
	UPROPERTY(EditAnywhere, Category = "Grass", meta = (ClampMin = 1.0))
	float RadiusCm = 60.0f;

	FVector2f GetVelocityCmPerSec() const { return VelocityCmPerSec; }

protected:
	//~ Begin UActorComponent Interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~ End UActorComponent Interface

private:
	FVector LastLocation = FVector::ZeroVector;
	FVector2f VelocityCmPerSec = FVector2f::ZeroVector;
};
