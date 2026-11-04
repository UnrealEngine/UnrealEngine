// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureData.h"

#include "MetaHumanCalibrationGeneratorConfig.h"
#include "MetaHumanCalibrationGeneratorOptions.h"

#include "MetaHumanCalibrationAutoFrameSelector.generated.h"

#define UE_API METAHUMANCALIBRATIONGENERATOR_API

UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMetaHumanCalibrationAutoFrameSelector : public UObject
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Frame Selector")
	UE_API TArray<int32> Run(const UFootageCaptureData* InCaptureData,
							 const UMetaHumanCalibrationGeneratorConfig* InConfig, 
							 const UMetaHumanCalibrationGeneratorOptions* InOptions);
};

#undef UE_API
