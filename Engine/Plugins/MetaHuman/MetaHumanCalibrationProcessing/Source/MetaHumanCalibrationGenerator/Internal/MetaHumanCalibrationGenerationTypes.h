// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

#include <atomic>

#include "MetaHumanCalibrationGenerationTypes.generated.h"

/** Stages of a calibration run, reported through FMetaHumanCalibrationCallbacks::OnStageChanged. */
enum class EMetaHumanCalibrationStage : uint8
{
	DetectingPattern,
	Solving,
	CreatingAsset
};

/**
 * Optional caller-controlled progress and cancellation for the UI-free overloads of
 * UMetaHumanCalibrationAutoFrameSelector::Run and UMetaHumanCalibrationGenerator::Process. A default-constructed
 * value runs silently to completion. Presentation (dialogs, notifications) belongs to the caller, not to the
 * operation.
 *
 * OnInitialized is called at most once, before the first OnProgress, with the number of frames to examine.
 * See each overload for the thread its callbacks run on.
 */
struct FMetaHumanCalibrationCallbacks
{
	TFunction<void(EMetaHumanCalibrationStage)> OnStageChanged;
	TFunction<void(int32 /*TotalFrameCount*/)> OnInitialized;
	TFunction<void(int32 /*CompletedFrameCount*/)> OnProgress;
	TFunction<bool()> ShouldCancel;
};

/**
 * The physical chessboard used to record the calibration footage: the board's square counts plus the
 * size of one square in centimeters. REQUIRED - a wrong board makes the solve or detection fail, or
 * silently produce garbage. Do NOT guess; if the dimensions are unknown, ask the user.
 * Must be asymmetric with mixed parity: one dimension odd, one even (e.g. 11x16). Equal or same-parity
 * dimensions (e.g. 10x10, 11x9) fail.
 */
USTRUCT(BlueprintType)
struct FMetaHumanCalibrationBoardConfig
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
 * A rectangle of a camera's video to search for the chessboard, as fractions of the frame from 0 to 1
 * with (0,0) at the top-left - e.g. MinX 0.5, MaxX 1.0 searches only the right half. Leave at the default
 * full frame (0,0,1,1) unless clutter outside the board's area is causing bad detections.
 */
USTRUCT(BlueprintType)
struct FMetaHumanCalibrationRegionOfInterest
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
 * Parameters for GenerateCalibration and ProposeCalibrationFrames, the struct counterpart of
 * UMetaHumanCalibrationGeneratorOptions that a caller can build without creating an object. Pass a
 * default-constructed value, or {}, and omitted fields keep the defaults documented below; do not replace omitted
 * numeric fields with zero. ProposeCalibrationFrames uses only MaximumEdgeBlurPercent and RegionCameraA/B.
 */
USTRUCT(BlueprintType)
struct FMetaHumanCalibrationGenerateParams
{
	GENERATED_BODY()

	/** Name of the created Camera Calibration asset. Default: empty, which derives "CC_" plus the capture asset's name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	FString AssetName;

	/** Content Browser path ("/Game/...") where the Camera Calibration asset is created. Default: empty,
	 *  which uses the content folder of the input capture asset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	FString PackagePath;

	/** Frames to calibrate with, as frame indices shared by both cameras; pass at least 3. Use the frames the user
	 *  named, or the ones you kept from ProposeCalibrationFrames. Default: empty, which selects frames automatically
	 *  and uses them without review - leave it empty only when the user asks for a fully automatic run. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	TArray<int32> SelectedFrames;

	/** Maximum allowed edge blur as a percentage of one chessboard square's width on screen; higher admits more frames.
	 *  Default: 8.0. Must be greater than 0 and no greater than 100. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	float MaximumEdgeBlurPercent = 8.0f;

	/** Search region for camera A (the first video stream). Default: the full frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	FMetaHumanCalibrationRegionOfInterest RegionCameraA;

	/** Search region for camera B (the second video stream). Default: the full frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	FMetaHumanCalibrationRegionOfInterest RegionCameraB;

	/** Save the created calibration asset (with the lens files it creates) and the capture it was added to; nothing else
	 *  is saved. Default: true. If saving
	 *  fails, the call still succeeds (the asset exists on the capture) and a warning is logged; do not retry, save
	 *  them from the editor. Ignored by ProposeCalibrationFrames. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Calibration")
	bool bAutoSaveAssets = true;
};

/** Success payload for GenerateCalibration. */
USTRUCT(BlueprintType)
struct FMetaHumanCalibrateResult
{
	GENERATED_BODY()

	/** Reprojection error of the solve in pixels; lower is better. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	double RMSError = 0.0;

	/** Object path of the created UCameraCalibration asset. The name gets a "_1" style suffix if one already
	 *  existed, so read it from here rather than predicting it. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	FSoftObjectPath CalibrationAssetPath;

	/** The frames requested for the solve: the caller's SelectedFrames, or the automatically selected ones. Where the
	 *  board is not detected in one of them, the solver uses a nearby frame instead or leaves it out. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	TArray<int32> FrameIndices;
};

/** Success payload for ProposeCalibrationFrames. */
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

//~ Lifecycle: the work runs on a thread pool worker and this object is returned immediately. Nothing else is
//~ guaranteed to keep it alive across the async gap, so it roots itself in Start() and unroots in Finish().
//~ Completion is first-wins (base class). Kept as a plain comment so it stays out of the model-visible schema.
/** Shared lifecycle, progress and cancellation for the calibration async results. */
UCLASS(Abstract, MinimalAPI)
class UMetaHumanCalibrationAsyncResultBase : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:

	/** Asks the running operation to stop; it then settles with an Error beginning [Canceled]. A request that
	 *  arrives while the calibration asset is being created is too late and has no effect. */
	UFUNCTION(meta = (PythonCallable), Category = "MetaHuman|Calibration")
	void Cancel();

	/** Fraction of the current stage done, 0 to 1; -1 until the stage's frame count is known. Automatic frame
	 *  selection and chessboard detection are separate stages, so progress restarts from 0 when detection begins. */
	UFUNCTION(meta = (PythonCallable), Category = "MetaHuman|Calibration")
	float GetProgress() const;

	/** Whether cancellation was requested through Cancel() or through the calling tool's cancellation token. Any thread. */
	bool ShouldCancel() const;

	/** Records progress. Any thread. */
	void SetTotalFrames(int32 InTotalFrames);
	void SetCompletedFrames(int32 InCompletedFrames);

	/** Roots this object for the duration of the async call. Game thread. */
	void Start();

	/** Releases the root taken in Start(). Any thread; idempotent. */
	void Finish();

private:

	bool bRooted = false;
	std::atomic_bool bCancelRequested = false;
	std::atomic<int32> TotalFrames = 0;
	std::atomic<int32> CompletedFrames = 0;
};

/** Async result for GenerateCalibration. */
UCLASS(MinimalAPI)
class UMetaHumanCalibrateAsyncResult : public UMetaHumanCalibrationAsyncResultBase
{
	GENERATED_BODY()

public:

	//~ The base class reflects the property literally named Value into the call's return on success.
	/** Success payload; unset on failure. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	FMetaHumanCalibrateResult Value;

	/** Completes successfully. Any thread. */
	bool SetValue(FMetaHumanCalibrateResult&& InValue);
};

/** Async result for ProposeCalibrationFrames. */
UCLASS(MinimalAPI)
class UMetaHumanProposeFramesAsyncResult : public UMetaHumanCalibrationAsyncResultBase
{
	GENERATED_BODY()

public:

	//~ The base class reflects the property literally named Value into the call's return on success.
	/** Success payload; unset on failure. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	FMetaHumanProposeFramesResult Value;

	/** Completes successfully. Any thread. */
	bool SetValue(FMetaHumanProposeFramesResult&& InValue);
};
