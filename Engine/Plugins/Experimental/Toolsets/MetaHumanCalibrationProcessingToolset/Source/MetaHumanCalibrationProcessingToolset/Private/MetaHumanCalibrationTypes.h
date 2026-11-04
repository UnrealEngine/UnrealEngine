// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"

#include "MetaHumanCalibrationTypes.generated.h"

//~ Carried by the async result's single reflected `Value` property; the ToolsetRegistry framework
//~ serializes exactly this struct into the tool call's return on success. This mechanism note is for
//~ maintainers - it is deliberately a plain comment so it stays out of the model-visible schema.
/**
 * Success payload for GenerateCalibration.
 */
USTRUCT(BlueprintType)
struct FMetaHumanCalibrateResult
{
	GENERATED_BODY()

	/** Reprojection error of the solve; lower is better. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	double RMSError = 0.0;

	/** Soft object path of the created UCameraCalibration asset. May carry a "_1" suffix if a same-named
	 *  asset already existed (the asset name auto-uniquifies). The asset name is the path leaf. Default: empty. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	FSoftObjectPath CalibrationAssetPath = FSoftObjectPath();
};

/**
 * Success payload for ProposeCalibrationFrames.
 */
USTRUCT(BlueprintType)
struct FMetaHumanProposeFramesResult
{
	GENERATED_BODY()

	/** Candidate frames that show the chessboard clearly enough to calibrate with. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	TArray<int32> FrameIndices;

	/** Convenience echo of FrameIndices.Num(). */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	int32 FrameCount = 0;
};

/**
 * A rectangle of a camera's video to search for the chessboard, as fractions of the frame from 0 to 1
 * with (0,0) at the top-left - e.g. MinX 0.5, MaxX 1.0 searches only the right half. Leave at the default
 * full frame (0,0,1,1) unless clutter outside the board's area is causing bad detections.
 */
USTRUCT(BlueprintType)
struct FCalibrationRegionOfInterest
{
	GENERATED_BODY()

	/** Left edge, 0..1 fraction of frame width. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MinX = 0.0f;

	/** Top edge, 0..1 fraction of frame height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MinY = 0.0f;

	/** Right edge, 0..1 (must be > MinX). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MaxX = 1.0f;

	/** Bottom edge, 0..1 (must be > MinY). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MaxY = 1.0f;
};

/**
 * The physical chessboard used to record the calibration footage: the board's square counts plus the
 * size of one square in centimeters. REQUIRED - a wrong board makes the solve or detection fail, or
 * silently produce garbage. Do NOT guess; if the dimensions are unknown, ask the user.
 * Must be asymmetric with mixed parity: one dimension odd, one even (e.g. 11x16). Equal or same-parity
 * dimensions (e.g. 10x10, 11x9) fail.
 */
USTRUCT(BlueprintType)
struct FCalibrationBoardConfig
{
	GENERATED_BODY()

	/** Number of squares across the board's width. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration", meta = (ClampMin = "1", ClampMax = "50"))
	int32 BoardPatternWidth = 11;

	/** Number of squares across the board's height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration", meta = (ClampMin = "1", ClampMax = "50"))
	int32 BoardPatternHeight = 16;

	/** Size of one chessboard square in centimeters. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	float BoardSquareSizeCm = 0.75f;
};

/**
 * Tuning for a calibration or frame-selection call. Pass a default-constructed object, or {}, and omitted
 * fields retain the defaults documented on each property below; do not replace omitted numeric fields with
 * zero. ONE EXCEPTION: GenerateCalibration requires a non-empty SelectedFrames, so {} is NOT valid for that
 * verb - see the SelectedFrames property.
 * ProposeCalibrationFrames uses only MaximumEdgeBlurPercent and RegionCameraA/RegionCameraB because it creates
 * no asset.
 */
USTRUCT(BlueprintType)
struct FCalibrationOptions
{
	GENERATED_BODY()

	/** Name of the created Camera Calibration asset. Default: empty, which derives "CC_" plus the capture asset's name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	FString AssetName;

	/** Content Browser path ("/Game/...") where the Camera Calibration asset is created. Default: empty,
	 *  which uses the content folder of the input capture asset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	FString PackagePath;

	/** Exact frames to calibrate with. Default: empty. REQUIRED to be non-empty by GenerateCalibration,
	 *  which does NOT select frames for you: call ProposeCalibrationFrames first, inspect and prune the
	 *  FrameIndices it returns, then pass the frames you kept here (at least 3). ProposeCalibrationFrames
	 *  ignores this field because it is what produces the candidates. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	TArray<int32> SelectedFrames;

	/** Maximum allowed edge blur as a percentage of one chessboard square's width on screen; higher admits more frames.
	 *  Default: 8.0. Must be greater than 0 and no greater than 100. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	float MaximumEdgeBlurPercent = 8.0f;

	/** Search region for camera A (the first video stream); see the struct description. Default:
	 *  (MinX=0, MinY=0, MaxX=1, MaxY=1), the full frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	FCalibrationRegionOfInterest RegionCameraA;

	/** Search region for camera B (the second video stream); see the struct description. Default:
	 *  (MinX=0, MinY=0, MaxX=1, MaxY=1), the full frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	FCalibrationRegionOfInterest RegionCameraB;

	/** Automatically save the created asset. Default: true. GenerateCalibration only; ignored by
	 *  ProposeCalibrationFrames. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	bool bAutoSaveAssets = true;
};
