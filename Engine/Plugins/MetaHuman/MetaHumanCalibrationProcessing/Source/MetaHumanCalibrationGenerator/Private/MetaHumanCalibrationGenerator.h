// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#include "MetaHumanStereoCalibrator.h"
#include "MetaHumanCalibrationPatternDetector.h"

#include "Widgets/MetaHumanCalibrationGeneratorOptions.h"
#include "Widgets/MetaHumanCalibrationGeneratorConfig.h"

#include "CaptureData.h"

#include "MetaHumanCalibrationGenerator.generated.h"

UCLASS(BlueprintType, Blueprintable)
class UMetaHumanCalibrationGenerator : public UObject
{
	GENERATED_BODY()

public:

	UMetaHumanCalibrationGenerator();

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	bool Init(const UMetaHumanCalibrationGeneratorConfig* InConfig);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	bool ConfigureCameras(const UFootageCaptureData* InCaptureData);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	bool Process(UFootageCaptureData* InCaptureData, const UMetaHumanCalibrationGeneratorOptions* InOptions);

	FMetaHumanCalibrationPatternDetector* GetPatternDetector();

	bool Reset(const UMetaHumanCalibrationGeneratorConfig* InConfig, const UFootageCaptureData* InCaptureData);

private:

	TStrongObjectPtr<const UMetaHumanCalibrationGeneratorConfig> Config;
	TSharedPtr<UE::Wrappers::FMetaHumanStereoCalibrator> StereoCalibrator;
	TUniquePtr<FMetaHumanCalibrationPatternDetector> PatternDetector;

	bool bCamerasConfigured = false;
};
