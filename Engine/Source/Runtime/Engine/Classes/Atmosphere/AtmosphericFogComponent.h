// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/ThreadSafeCounter.h"
#include "UObject/ObjectMacros.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"


#include "AtmosphericFogComponent.generated.h"

/**
 *	Used to create fogging effects such as clouds.
 */
UCLASS(ClassGroup=Rendering, collapsecategories, hidecategories=(Object, Mobility, Activation, "Components|Activation"), editinlinenew, meta=(BlueprintSpawnableComponent), MinimalAPI, notplaceable)
class UE_DEPRECATED(4.26, "Please use the SkyAtmosphere component instead.") UAtmosphericFogComponent : public USkyAtmosphereComponent
{
	GENERATED_UCLASS_BODY()

	~UAtmosphericFogComponent();

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetDefaultBrightness(float NewBrightness) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetDefaultLightColor(FLinearColor NewLightColor) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetSunMultiplier(float NewSunMultiplier) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetFogMultiplier(float NewFogMultiplier) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetDensityMultiplier(float NewDensityMultiplier) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetDensityOffset(float NewDensityOffset) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetDistanceScale(float NewDistanceScale) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetAltitudeScale(float NewAltitudeScale) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetStartDistance(float NewStartDistance) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetDistanceOffset(float NewDistanceOffset) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void DisableSunDisk(bool NewSunDisk) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void DisableGroundScattering(bool NewGroundScattering) {}

	/** Deprecated */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|AtmosphericFog")
	void SetPrecomputeParams(float DensityHeight, int32 MaxScatteringOrder, int32 InscatterAltitudeSampleNum) {}

protected:

public:

protected:

public:
	
	//~ Begin UObject Interface. 
	virtual bool IsPostLoadThreadSafe() const override;
	virtual void Serialize(FArchive& Ar) override;
	//~ End UObject Interface;

private:

};
