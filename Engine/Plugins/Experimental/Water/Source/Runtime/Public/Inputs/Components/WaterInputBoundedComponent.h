// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WaterCommon.h"
#include "Inputs/WaterInputBounds.h"
#include "Math/Interval.h"
#include "Inputs/Components/WaterInputComponent.h"

#include "WaterInputBoundedComponent.generated.h"

class FWaterInputProxy;
class UPrimitiveComponent;
class USplineComponent;

/** Optional base class for water input components that apply to an area of the world. */
UCLASS(Abstract, ClassGroup = (Water))
class UWaterInputBoundedComponent
	: public UWaterInputComponent
{
	GENERATED_BODY()

public:
	// Begin UActorComponent interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	// End UActorComponent interface

	UE::Geometry::FOrientedBox3d GetWaterInputBounds() const;

	/** Sets the oriented footprint, bounds mode and any spline points together. */
	void FillProxyBoundsData(FWaterInputProxy& InOutProxy) const;

	WATER_API void SetBoundsMode(EWaterInputBoundsMode InBoundsMode);
	WATER_API virtual void UpdateWaterZone(bool bReassign = true) override;

protected:
	virtual FBox2D GetWaterInputZoneBounds() const override;
	UE::Geometry::FOrientedBox3d GetWaterInputFootprint() const;
	void OnBoundsChanged();
	void RefreshBoundsObservers();
	void OnBoundsTransformChanged(USceneComponent* Component, EUpdateTransformFlags Flags, ETeleportType Teleport);
	TWeakObjectPtr<USplineComponent> ObservedSpline;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> ObservedBoundsComponents;

	/** Vertical displacement applied around the water surface; inputs that only attenuate it return zero. */
	virtual FFloatInterval GetDisplacementZRange() const { return FFloatInterval(0.0f, 0.0f); }

#if WITH_EDITOR
	// Used to detect/respond to spline changes; fires for any object change and is filtered in the handler.
	virtual void OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent);
#endif

protected:
	UPROPERTY(EditAnywhere, Category = "Settings")
	EWaterInputBoundsMode BoundsMode = EWaterInputBoundsMode::Radius;

	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = "1.0", UIMin = "1.0", UIMax = "10000.0", SliderExponent = "10.0", EditCondition = "BoundsMode == EWaterInputBoundsMode::Radius"))
	float Radius = 1000.0f;

	UPROPERTY(EditAnywhere, Category = "Settings", meta = (InlineEditConditionToggle))
	bool bUseMaxDistance = false;

	/** Maximum distance from a viewer to the nearest point on the input's bounds; beyond this the input is
	 *  skipped entirely. */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = "0.0", EditCondition = "bUseMaxDistance"))
	float MaxDistance = 100000.0f;

	/** Proportion of MaxDistance over which the input's weight ramps down, reaching zero at MaxDistance
	 *  (e.g. 0.1 fades over the last 10% of the range). Zero gives a hard cutoff. */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bActive && bUseMaxDistance"))
	float MaxDistanceFeather = 0.1f;
};
