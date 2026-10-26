// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "CaptureData.h"

#include "MetaHumanRobustFeatureMatcher.h"
#include "MetaHumanCalibrationDiagnosticsOptions.h"

#include "UMetaHumanRobustFeatureMatcher.generated.h"

USTRUCT(BlueprintType, Blueprintable)
struct FCameraPoints
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman | Calibration Diagnostics")
	TArray<FVector2D> Points;
};

USTRUCT(BlueprintType, Blueprintable)
struct FDetectedFeatures
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman | Calibration Diagnostics")
	int32 FrameIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman | Calibration Diagnostics")
	TArray<FVector> Points3d;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman | Calibration Diagnostics")
	TArray<FCameraPoints> CameraPoints;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman | Calibration Diagnostics")
	TArray<FCameraPoints> Points3dReprojected;

	bool IsValid() const;
};

namespace UE::MetaHuman::CalibrationDiagnostics
{

/**
 * The areas of interest as boxes, unset for a zero-size area (the full frame). Unset result, with the reason logged,
 * if an area is inverted or there are more areas than cameras.
 */
TOptional<TArray<TOptional<FBox2D>>> GetAreasOfInterest(const TArray<FMetaHumanAreaOfInterest>& InAreas);

/** Keeps the points whose detected position lies inside the area of every camera that has one, in all of InOutFeatures' arrays. */
void KeepPointsInAreasOfInterest(const TArray<TOptional<FBox2D>>& InAreas, FDetectedFeatures& InOutFeatures);

}

UCLASS(BlueprintType, Blueprintable)
class UMetaHumanRobustFeatureMatcher : public UObject
{
	GENERATED_BODY()
public:

	UMetaHumanRobustFeatureMatcher();

	/**
	 * Prepares matching for a stereo capture. Reads the options now; later changes to them need another Init.
	 * Fails if an area of interest is inverted or there are more areas than cameras. Any failure leaves the matcher
	 * uninitialized, even if an earlier Init succeeded.
	 */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Diagnostics")
	bool Init(UFootageCaptureData* InCaptureData, UMetaHumanCalibrationDiagnosticsOptions* InOptions);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Diagnostics")
	bool DetectFeatures(int64 InFrame);

	/**
	 * The features detected for InFrame. With areas of interest set at Init, only the points whose detected position lies
	 * inside every camera's area are returned; the arrays stay parallel, one entry per point.
	 */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Diagnostics")
	FDetectedFeatures GetFeatures(int64 InFrame);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Diagnostics")
	TArray<FString> GetImagePaths(const FString& InCameraName);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Diagnostics")
	TArray<FString> GetCameraNames() const;

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Diagnostics")
	TArray<FIntVector2> GetImageSizes() const;

private:

	TMap<FString, TArray<FString>> StereoPairImagePaths;
	TMap<FString, FIntVector2> StereoPairImageSizes;

	/** Area of interest per camera, in camera order; unset means the full frame. */
	TArray<TOptional<FBox2D>> AreasOfInterest;
	TSharedPtr<UE::Wrappers::FMetaHumanRobustFeatureMatcher> FeatureMatcher;
};