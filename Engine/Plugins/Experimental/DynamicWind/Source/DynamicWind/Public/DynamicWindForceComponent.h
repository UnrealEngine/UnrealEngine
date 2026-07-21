// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SphereComponent.h"
#include "CoreMinimal.h"
#include "DynamicWindParameters.h"

#include "DynamicWindForceComponent.generated.h"

/**
 * Registers a dynamic wind force whose origin and radius follow this component's
 * world transform and SphereRadius. Inherits from USphereComponent so the engine's
 * built-in shape rendering and resize handle work without a custom visualizer.
 *
 * Strength and FalloffPower are BlueprintReadOnly; use the Set* accessors (or edit
 * in the details panel) so changes propagate to the subsystem. Direct writes are
 * not observed.
 */
UCLASS(ClassGroup = (DynamicWind), meta = (BlueprintSpawnableComponent),
       HideCategories = (Collision, Physics, Lighting, Rendering, Mobility, LOD,
                         Navigation, Tags, Cooking, Activation, ComponentTick,
                         Replication, ComponentReplication, AssetUserData))
class DYNAMICWIND_API UDynamicWindForceComponent : public USphereComponent
{
	GENERATED_BODY()

public:
	UDynamicWindForceComponent();

	UFUNCTION(BlueprintCallable, Category = "DynamicWind|Force")
	void SetStrength(float InStrength);

	UFUNCTION(BlueprintCallable, Category = "DynamicWind|Force")
	void SetFalloffPower(float InFalloffPower);

	UFUNCTION(BlueprintPure, Category = "DynamicWind|Force")
	float GetStrength() const { return Strength; }

	UFUNCTION(BlueprintPure, Category = "DynamicWind|Force")
	float GetFalloffPower() const { return FalloffPower; }

protected:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWind|Force",
	          meta = (ClampMin = "0.0",
	                  Tooltip = "Pressure differential at force origin in pascals (Pa). Reference values: ~30 Pa = walking person, ~100 Pa = vehicle pass, ~500 Pa = grenade close-range, ~1000 Pa = strong shockwave. Multiplied by per-bone DragArea (m^2) at evaluation to produce force in newtons."))
	float Strength = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWind|Force",
	          meta = (ClampMin = "0.5", ClampMax = "4.0"))
	float FalloffPower = 2.0f;

	/** Slow strength variance amplitude. 0 = constant strength, 1 = swings between 0 and 2x Strength. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Force",
	          meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float StrengthVarianceAmount = 0.0f;

	/** Frequency of the slow strength modulation in Hz. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Force",
	          meta = (ClampMin = "0.0"))
	float StrengthVarianceFrequency = 0.3f;

	//~ Begin UActorComponent Interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	//~ End UActorComponent Interface

	virtual void TickComponent(float DeltaTime, enum ELevelTick TickType,
	                            FActorComponentTickFunction* ThisTickFunction) override;

	//~ Begin USceneComponent Interface
	virtual void OnUpdateTransform(EUpdateTransformFlags UpdateTransformFlags,
	                               ETeleportType Teleport = ETeleportType::None) override;
	//~ End USceneComponent Interface

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	void RegisterWithSubsystem();
	void UnregisterFromSubsystem();
	void PushUpdate();
	bool ShouldTick() const;

	FDynamicWindForceParameters BuildParameters() const;

	UPROPERTY(Transient, NonTransactional)
	FDynamicWindForceHandle Handle;
};
