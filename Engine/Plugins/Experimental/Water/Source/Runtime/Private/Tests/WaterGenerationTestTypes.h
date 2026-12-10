// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GerstnerWaterWaves.h"
#include "WaterWaves.h"
#include "Inputs/IWaterInput.h"
#include "Inputs/Components/WaterInputWavesComponent.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

#include "WaterGenerationTestTypes.generated.h"

/** Reflected test input for readiness and garbage-collection tests; UHT requires this declaration in a header. */
UCLASS(Transient)
class UWaterGenerationTestInput : public UObject, public IWaterInput
{
	GENERATED_BODY()

public:
	// Begin IWaterInput interface
	virtual bool IsReady() const override { return bReady; }
	virtual FWaterInputProxy* CreateWaterInputProxy() const override { return ProxyFactory ? ProxyFactory() : nullptr; }
	// End IWaterInput interface

	/** Readiness controlled by the test without a production actor or component. */
	bool bReady = true;

	/** Optional proxy factory for publication tests without production input components. */
	TFunction<FWaterInputProxy*()> ProxyFactory;
};

/** Wave-source fixture for testing proxy creation without a concrete wave generator. */
UCLASS(Transient, Hidden, HideDropdown, NotBlueprintable)
class UWaterGenerationTestWaves : public UWaterWaves
{
	GENERATED_BODY()

public:
	virtual FWaterInputWavesProxy* CreateRenderProxy() const override { return ProxyFactory ? ProxyFactory() : nullptr; }
#if WITH_EDITOR
	virtual bool SupportsDirectionMode(EWaterWaveDirectionMode Mode) const override { return !RestrictedDirectionModes.Contains(Mode); }
#endif
	virtual float GetMaxWaveHeight() const override { return 50.0f; }
	virtual float GetWaveHeightAtPosition(const FVector&, float, float, FVector& OutNormal) const override { OutNormal = FVector::UpVector; return 0.0f; }
	virtual float GetSimpleWaveHeightAtPosition(const FVector&, float, float) const override { return 0.0f; }
	virtual float GetWaveAttenuationFactor(const FVector&, float, float) const override { return 1.0f; }

	TFunction<FWaterInputWavesProxy*()> ProxyFactory;
#if WITH_EDITOR
	TArray<EWaterWaveDirectionMode> RestrictedDirectionModes;
#endif
};

/** Supplies arbitrary custom-generator output to verify the shared Gerstner validation boundary. */
UCLASS(Transient, Hidden, HideDropdown, NotBlueprintable)
class UWaterGenerationTestGerstnerGenerator : public UGerstnerWaterWaveGeneratorBase
{
	GENERATED_BODY()

public:
	virtual void GenerateGerstnerWaves_Implementation(TArray<FGerstnerWave>& OutWaves) const override { OutWaves = Waves; }
	TArray<FGerstnerWave> Waves;
};

/** Exposes authored settings to component tests without adding production setters. */
UCLASS(Transient, Hidden, HideDropdown, NotBlueprintable)
class UWaterGenerationTestWavesComponent : public UWaterInputWavesComponent
{
	GENERATED_BODY()

public:
	void SetTestWaves(UWaterWavesBase* InWaves) { SetWaterWaves(InWaves); }
	void SetTestWeight(float InWeight) { SetWeight(InWeight); }
	void SetTestActive(bool bInActive) { bActive = bInActive; }
	FWaterInputDirectionSettings& GetTestDirection() { return WaveDirection; }
};
