// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "MetaHumanCalibrationGeneratorOptions.h"
#include "MetaHumanCalibrationGeneratorConfig.h"
#include "MetaHumanCalibrationGenerationTypes.h"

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
	Unknown,
	Canceled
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

/**
 * Generates a stereo camera calibration from footage of a calibration chessboard.
 *
 * GenerateCalibration solves the calibration in one asynchronous call that keeps the editor responsive and can be
 * canceled. Pair it with MetaHumanCalibrationAutoFrameSelector.ProposeCalibrationFrames: unless the user named the
 * frames, propose frames first, prune them, then pass them to GenerateCalibration.
 *
 * Step by step (C++, Python, Blueprint): Init with the board, ConfigureCameras with the capture, then Process with the
 * options; read the outcome with GetLastRMSError / GetLastErrorStruct.
 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMetaHumanCalibrationGenerator : public UObject, public IToolsetProvider
{
	GENERATED_BODY()

public:

	UE_API UMetaHumanCalibrationGenerator();

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API bool Init(const UMetaHumanCalibrationGeneratorConfig* InConfig);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API bool ConfigureCameras(const UFootageCaptureData* InCaptureData);

	/** Runs the calibration, showing progress notifications in the editor. */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API bool Process(UFootageCaptureData* InCaptureData, const UMetaHumanCalibrationGeneratorOptions* InOptions);

	/**
	 * Runs the calibration without any UI. Once InCallbacks.ShouldCancel returns true the run stops and fails with
	 * the Canceled error code; the final solve cannot be interrupted, but a cancel during it is honoured before the
	 * asset is created. OnStageChanged runs on the calling thread; OnProgress and ShouldCancel may run on pattern
	 * detection worker threads, so they must be thread-safe.
	 */
	UE_API bool Process(UFootageCaptureData* InCaptureData, const UMetaHumanCalibrationGeneratorOptions* InOptions, const FMetaHumanCalibrationCallbacks& InCallbacks);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API double GetLastRMSError() const;

	/** The calibration asset created by the last successful Process, or an empty path. */
	UE_API FSoftObjectPath GetLastCreatedCalibration() const;

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API FString GetLastError();

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	UE_API FMetaHumanCalibrationGeneratorError GetLastErrorStruct();

	UE_API bool Reset(const UMetaHumanCalibrationGeneratorConfig* InConfig, const UFootageCaptureData* InCaptureData);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman | Calibration Generator")
	static UE_API bool ExportCalibration(UCameraCalibration* InCameraCalibration, const FDirectoryPath& InPath);

	/**
	 * Solve stereo camera calibration from footage containing a calibration chessboard, creating a
	 * UCameraCalibration asset and adding it to the capture. Returns the RMS reprojection error (lower is better),
	 * the created asset's path and the frames requested for the solve, in this one call.
	 * Frames: if the frame set is already known (for example the user named the frames), pass them in
	 * Params.SelectedFrames (at least 3) - do not call ProposeCalibrationFrames first. If it is not known, call
	 * MetaHumanCalibrationAutoFrameSelector.ProposeCalibrationFrames first, drop any redundant or low-value frames
	 * from its FrameIndices, and pass what remains here. Leave SelectedFrames empty only when the user explicitly
	 * asks for a fully automatic run: frames are then selected automatically and used without review.
	 * The two cameras may differ in resolution, frame rate and start timecode; frame indices refer to the frames
	 * both cameras share once aligned by timecode.
	 * Failures carry a classified [Label]-prefixed reason in the result's Error string:
	 *   [InvalidCaptureData] [ZeroOrBadFrameRate] [FrameResolutionFailed] [NoMatchingFrames] Fix the capture asset, not this call.
	 *   [InvalidBoardConfig] [InvalidOptions] [InvalidOutputPath] Fix the named argument.
	 *   [ChessboardNotFound] Too few frames with a detectable board; follow the message's advice.
	 *   [SolverError] The solve failed on valid input; an unchanged retry will fail.
	 *   [AssetCreationFailed] Fix the content folder permissions or source-control lock, then retry once.
	 *   [Canceled] The run was stopped before the asset was created; nothing was changed. Do not retry unless asked.
	 *   A cancel that arrives while the asset is being created is too late: the call then succeeds.
	 * NOT retry-safe after success: the asset name auto-uniquifies, so calling this again on the same capture
	 * creates a SECOND asset with a _1 suffix. Read the path from the result; do NOT re-run this to re-check it.
	 *
	 * @param CaptureData    The stereo UFootageCaptureData asset to calibrate (footage containing a calibration chessboard).
	 * @param BoardConfig    The real chessboard used to record the footage - see FMetaHumanCalibrationBoardConfig.
	 *                       REQUIRED; do NOT guess or pass an empty or symmetrical board.
	 * @param Params         Optional; see FMetaHumanCalibrationGenerateParams for defaults. Do not replace omitted
	 *                       numeric fields with zero.
	 * @return A pending async result. Read Error first: when empty, Value carries the RMS error, the created
	 *         asset's object path and the frames requested. From Python, Cancel() and GetProgress() on the result
	 *         stop the run and report its progress.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "MetaHuman|Calibration")
	static UE_API UMetaHumanCalibrateAsyncResult* GenerateCalibration(
		UFootageCaptureData* CaptureData,
		FMetaHumanCalibrationBoardConfig BoardConfig,
		FMetaHumanCalibrationGenerateParams Params = FMetaHumanCalibrationGenerateParams());

	/**
	 * Save a chessboard description to a JSON file, the board config file the Calibration Generator's Config > Save Config
	 * writes, so the editor can open it too. Overwrites an existing file and creates missing folders.
	 * Raises with a [Label]-prefixed reason:
	 *   [InvalidBoardConfig] BoardConfig is invalid; nothing is written.
	 *   [InvalidFilePath] FilePath is empty or relative (including drive-relative, like C:Board.json); nothing is written.
	 *   [FileError] The file could not be written.
	 *
	 * @param BoardConfig  The chessboard to save - see FMetaHumanCalibrationBoardConfig.
	 * @param FilePath     Absolute path of the .json file to write.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "MetaHuman|Calibration")
	static UE_API void SaveBoardConfig(FMetaHumanCalibrationBoardConfig BoardConfig, const FString& FilePath);

	/**
	 * Load a chessboard description from a board config file written by SaveBoardConfig or the Calibration Generator's
	 * Config > Save Config, ready to pass to GenerateCalibration or ProposeCalibrationFrames.
	 * Raises with a [Label]-prefixed reason:
	 *   [InvalidFilePath] FilePath is empty, relative (including drive-relative, like C:Board.json), or no file exists there.
	 *   [FileError] The file is not a board config: not JSON, a board field is missing or not a number, or a square count is not a whole number.
	 *   [InvalidBoardConfig] The file describes an invalid board.
	 *
	 * @param FilePath  Absolute path of the .json file to read.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "MetaHuman|Calibration")
	static UE_API FMetaHumanCalibrationBoardConfig LoadBoardConfig(const FString& FilePath);

private:

	TSharedPtr<UE::Wrappers::FMetaHumanStereoCalibrator> StereoCalibrator;
	double LastRMSError = 0.0f;
	FSoftObjectPath LastCreatedCalibration;
	FMetaHumanCalibrationGeneratorError ErrorStruct;

	bool bInitialized = false;
	bool bCamerasConfigured = false;
	int32 PatternWidth = 0;
	int32 PatternHeight = 0;
	float PatternSquareSize = 0.0f;
};

#undef UE_API
