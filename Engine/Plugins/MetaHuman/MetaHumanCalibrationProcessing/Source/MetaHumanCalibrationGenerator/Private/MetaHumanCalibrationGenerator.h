// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#include "MetaHumanStereoCalibrator.h"
#include "MetaHumanCalibrationGeneratorOptions.h"
#include "MetaHumanCalibrationGeneratorConfig.h"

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

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	double GetLastRMSError() const;

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	FString GetLastError();

	bool Reset(const UMetaHumanCalibrationGeneratorConfig* InConfig, const UFootageCaptureData* InCaptureData);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	static bool ExportCalibration(UCameraCalibration* InCameraCalibration, const FDirectoryPath& InPath);

private:

	TSharedPtr<UE::Wrappers::FMetaHumanStereoCalibrator> StereoCalibrator;
	double LastRMSError = 0.0f;
	FString ErrorMessage;

	bool bInitialized = false;
	bool bCamerasConfigured = false;
	int32 PatternWidth = 0;
	int32 PatternHeight = 0;
	float PatternSquareSize = 0.0f;
};
