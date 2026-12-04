// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "OrientedBoxTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "WaterCommon.h"

#include "WaterInputDirectionSettings.generated.h"

class FWaterInputWavesProxy;
class UTexture;

/** Direction settings copied into a wave input proxy when it is published. */
USTRUCT()
struct FWaterInputDirectionSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Waves")
	EWaterWaveDirectionMode DirectionMode = EWaterWaveDirectionMode::Directional;

	UPROPERTY(EditAnywhere, Category = "Waves", meta = (EditCondition = "DirectionMode == EWaterWaveDirectionMode::Radial || DirectionMode == EWaterWaveDirectionMode::Spline || DirectionMode == EWaterWaveDirectionMode::FlowAligned", EditConditionHides))
	bool bFlipDirection = false;

	UPROPERTY(EditAnywhere, Category = "Waves", meta = (UIMin = "0.0", UIMax = "360.0", EditCondition = "DirectionMode == EWaterWaveDirectionMode::Directional", EditConditionHides))
	float DirectionHeadingAngle = 0.0f;

	/** XY directions in the input box's local axes; both the texture mapping and directions rotate with the input. */
	UPROPERTY(EditAnywhere, Category = "Waves", meta = (EditCondition = "DirectionMode == EWaterWaveDirectionMode::DirectionTexture", EditConditionHides))
	TObjectPtr<UTexture> DirectionTexture;

	/** False while the authored direction texture is compiling. */
	bool IsReady() const;

	/** Copies direction settings and the authored texture resource into a new render proxy. */
	void FillProxy(FWaterInputWavesProxy& InOutProxy) const;
};
