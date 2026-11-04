// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#include "MetaHumanCalibrationGeneratorOptions.h"
#include "MetaHumanCalibrationGeneratorConfig.h"

#include "CaptureData.h"

#include "MetaHumanCalibrationGenerator.generated.h"

#define UE_API METAHUMANCALIBRATIONGENERATOR_API

namespace UE::Wrappers
{
class FMetaHumanStereoCalibrator;
}

UENUM(BlueprintType)
enum class EMetaHumanCalibrationGeneratorErrorCode : uint8
{
	None,
	InvalidConfig,
	InvalidCaptureData,
	InvalidOptions,
	FrameResolutionFailed,
	NoMatchingFrames,
	InsufficientFrames,
	CalibrationFailed,
	AssetCreationFailed,
	Unknown
};

USTRUCT(BlueprintType)
struct FMetaHumanCalibrationGeneratorError
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman | Calibration Generator")
	EMetaHumanCalibrationGeneratorErrorCode Code = EMetaHumanCalibrationGeneratorErrorCode::None;

	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman | Calibration Generator")
	FString Message;

	void Reset();
};

UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMetaHumanCalibrationGenerator : public UObject
{
	GENERATED_BODY()

public:

	UE_API UMetaHumanCalibrationGenerator();

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API bool Init(const UMetaHumanCalibrationGeneratorConfig* InConfig);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API bool ConfigureCameras(const UFootageCaptureData* InCaptureData);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API bool Process(UFootageCaptureData* InCaptureData, const UMetaHumanCalibrationGeneratorOptions* InOptions);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API double GetLastRMSError() const;

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API FString GetLastError();

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API FMetaHumanCalibrationGeneratorError GetLastErrorStruct();

	UE_API bool Reset(const UMetaHumanCalibrationGeneratorConfig* InConfig, const UFootageCaptureData* InCaptureData);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	static UE_API bool ExportCalibration(UCameraCalibration* InCameraCalibration, const FDirectoryPath& InPath);

private:

	TSharedPtr<UE::Wrappers::FMetaHumanStereoCalibrator> StereoCalibrator;
	double LastRMSError = 0.0f;
	FMetaHumanCalibrationGeneratorError ErrorStruct;

	bool bInitialized = false;
	bool bCamerasConfigured = false;
	int32 PatternWidth = 0;
	int32 PatternHeight = 0;
	float PatternSquareSize = 0.0f;
};

#undef UE_API
