// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SphereComponent.h"
#include "CoreMinimal.h"
#include "PrimitiveSceneProxy.h"
#include "DynamicWindParameters.h"

#include "DynamicWindForceComponent.generated.h"

/**
 * Registers a dynamic wind force whose origin and radius follow this component's
 * world transform and SphereRadius. The custom scene proxy visualizes the selected force basis.
 *
 * Runtime-mutated force properties are BlueprintReadOnly; use the Set* accessors (or edit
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

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetStrength(float InStrength);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetFalloffPower(float InFalloffPower);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetType(EDynamicWindForceType InType);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetBasis(EDynamicWindForceBasis InBasis);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetSwirlCoreRadius(float InSwirlCoreRadius);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetConeAngle(float InConeAngle);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetHalfHeight(float InHalfHeight);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetTurbulenceScale(float InTurbulenceScale);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetTurbulenceRate(float InTurbulenceRate);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetExpansionSpeed(float InExpansionSpeed);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetShellDuration(float InShellDuration);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetSuctionStrength(float InSuctionStrength);

	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void SetLobeAmount(float InLobeAmount);

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetStrength() const { return Strength; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetFalloffPower() const { return FalloffPower; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	EDynamicWindForceType GetType() const { return Type; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	EDynamicWindForceBasis GetBasis() const { return Basis; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetSwirlCoreRadius() const { return SwirlCoreRadius; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetConeAngle() const { return ConeAngleDegrees; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetHalfHeight() const { return HalfHeight; }

	/** Authored half-height with the shapes that ignore it folded out. Single source of truth for
	 *  the proxy, the bounds and the GPU upload, which previously disagreed. */
	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetEffectiveHalfHeight() const
	{
		return (Type == EDynamicWindForceType::Shockwave || Basis == EDynamicWindForceBasis::Cone)
			? 0.0f
			: FMath::Max(HalfHeight, 0.0f);
	}

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetTurbulenceScale() const { return TurbulenceScale; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetTurbulenceRate() const { return TurbulenceRate; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetExpansionSpeed() const { return ExpansionSpeed; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetShellDuration() const { return ShellDuration; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetSuctionStrength() const { return SuctionStrength; }

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	FVector GetLobeDirection() const
	{
		return Basis == EDynamicWindForceBasis::Swirl ? GetUpVector() : GetForwardVector();
	}

	UFUNCTION(BlueprintPure, Category = "DynamicWindForce")
	float GetLobeAmount() const { return LobeAmount; }

	/** Starts a wide, expanding shockwave from the component's current location. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWindForce")
	void TriggerShockwave();

protected:
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce",
	          meta = (ClampMin = "0.0",
	                  Tooltip = "Pressure differential at force origin in pascals (Pa). Reference values: ~30 Pa = walking person, ~100 Pa = vehicle pass, ~500 Pa = grenade close-range, ~1000 Pa = strong shockwave. Multiplied by per-bone DragArea (m^2) at evaluation to produce force in newtons."))
	float Strength = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce",
	          meta = (ClampMin = "0.0", ClampMax = "4.0",
	                  EditCondition = "Basis != EDynamicWindForceBasis::Directional", EditConditionHides))
	float FalloffPower = 2.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce")
	EDynamicWindForceType Type = EDynamicWindForceType::Steady;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce")
	EDynamicWindForceBasis Basis = EDynamicWindForceBasis::Radial;

	/** Shockwave expansion speed in centimeters per second. Must be above zero for TriggerShockwave to fire. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "1.0", EditCondition = "Type == EDynamicWindForceType::Shockwave", EditConditionHides))
	float ExpansionSpeed = 3000.0f;

	/** Duration of the shockwave shell in seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "0.0", EditCondition = "Type == EDynamicWindForceType::Shockwave", EditConditionHides))
	float ShellDuration = 0.12f;

	/** Multiplier for the negative pressure lobe. 1 = physical amplitude. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "0.0", ClampMax = "4.0", EditCondition = "Type == EDynamicWindForceType::Shockwave", EditConditionHides))
	float SuctionStrength = 1.0f;

	/** Extends the volume forward along the forward axis. Zero produces a sphere. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "0.0", EditCondition = "Type != EDynamicWindForceType::Shockwave && Basis != EDynamicWindForceBasis::Cone", EditConditionHides))
	float HalfHeight = 0.0f;

	/** Radius at which swirl tangential speed peaks, in centimeters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "1.0", EditCondition = "Basis == EDynamicWindForceBasis::Swirl", EditConditionHides))
	float SwirlCoreRadius = 100.0f;

	/** Cone half-angle in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "1.0", ClampMax = "89.0", EditCondition = "Basis == EDynamicWindForceBasis::Cone", EditConditionHides))
	float ConeAngleDegrees = 30.0f;

	/** 0 = spherical wave, 1 = maximum directional speed and amplitude bias. Radial basis only. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "Basis == EDynamicWindForceBasis::Radial", EditConditionHides))
	float LobeAmount = 0.0f;

	/** Multiplier for per-force turbulence amplitude. 0 = smooth, 1 = default, 4 = strong. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "0.0", ClampMax = "100.0"))
	float TurbulenceScale = 1.0f;

	/** Multiplier for per-force turbulence rate. 1 = default, 4 = faster variation. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DynamicWindForce", meta = (ClampMin = "0.0", ClampMax = "100.0"))
	float TurbulenceRate = 1.0f;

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

	/** True while a triggered shockwave is still sweeping its volume. */
	bool IsShockwaveActive() const;

	/** Seconds from trigger until the shell's trailing edge clears the furthest bone. */
	float GetShockwaveDurationSeconds() const;

	/** Retires a finished shockwave so it stops being uploaded. Returns true if it retired this call. */
	bool UpdateShockwaveExpiry();

	FDynamicWindForceParameters BuildParameters() const;

	float ShockwaveStartTime = -1.0f;

	UPROPERTY(Transient, NonTransactional)
	FDynamicWindForceHandle Handle;
};
