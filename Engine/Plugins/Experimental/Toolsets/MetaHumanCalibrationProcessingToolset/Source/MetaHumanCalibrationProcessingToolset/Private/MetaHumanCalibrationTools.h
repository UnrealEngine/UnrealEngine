// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MetaHumanCalibrationTypes.h"

#include "MetaHumanCalibrationTools.generated.h"

class UFootageCaptureData;
class UMetaHumanCalibrateAsyncResult;
class UMetaHumanProposeFramesAsyncResult;

/**
 * Tools for solving MetaHuman stereo camera calibration from footage containing a calibration
 * chessboard, and for building the frame set used to do it.
 *
 * Both tools are long-running (chessboard detection and the calibration solve can take from seconds
 * to minutes): each returns an async result that completes - resolving into that same call's return -
 * when the work finishes, keeping the editor responsive in the meantime. Failures carry a classified,
 * [Label]-prefixed reason in that result's Error string - there is no separate error code field; read
 * the string for the cause and the fix. Editor-only.
 *
 * Routing between the two: if the frame set is already known (for example the user named the frames),
 * call GenerateCalibration directly - do not call ProposeCalibrationFrames first. If it is not known,
 * call ProposeCalibrationFrames first, drop any redundant or low-value frames from its FrameIndices,
 * and pass what remains as Options.SelectedFrames into GenerateCalibration.
 */
UCLASS(BlueprintType, Hidden)
class UMetaHumanCalibrationTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	/**
	 * Solve stereo camera calibration from footage containing a calibration chessboard, creating a
	 * UCameraCalibration asset. Returns the RMS reprojection error (lower is better) and the created
	 * asset's path directly, in this one call.
	 * REQUIRES a non-empty Options.SelectedFrames (at least 3) and selects no frames itself - an empty
	 * set fails immediately. See the class doc for when to call ProposeCalibrationFrames first.
	 * For example an Error beginning [MismatchedVideos] means the two cameras' videos differ in frame
	 * rate, resolution, or timecode - fix the capture asset, not this call.
	 * NOT retry-safe after success: because the asset name auto-uniquifies, calling this again on the same
	 * capture creates a SECOND asset with a _1 suffix. The path you get back IS the created asset - read it
	 * from the result; do NOT re-run this to re-check the asset.
	 *
	 * @param CaptureData    The stereo UFootageCaptureData asset to calibrate (footage containing a
	 *                       calibration chessboard).
	 * @param BoardConfig    The real chessboard used to record the footage - see FCalibrationBoardConfig.
	 *                       REQUIRED; do NOT guess or pass an empty or symmetrical board.
	 * @param Options        FCalibrationOptions tuning; see its per-property docs for defaults. Do not
	 *                       replace omitted numeric fields with zero. SelectedFrames is REQUIRED here -
	 *                       do NOT pass {} or an empty array.
	 * @return The RMS reprojection error and the created UCameraCalibration asset's object path on
	 *         success; otherwise Error.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MetaHuman|Calibration")
	static UMetaHumanCalibrateAsyncResult* GenerateCalibration(
		UFootageCaptureData* CaptureData,
		FCalibrationBoardConfig BoardConfig,
		FCalibrationOptions Options
	);

	/**
	 * Run automatic frame selection over a capture and return the CANDIDATE frames that show the
	 * chessboard clearly enough to calibrate with - as a list of frame indices you can reason over and edit.
	 * Read-only: creates NO asset and does not calibrate. See the class doc for when to call this before
	 * GenerateCalibration.
	 * An Error beginning [ChessboardNotFound] means the footage cannot be calibrated as-is - re-shoot with
	 * a clearer, closer board.
	 *
	 * @param CaptureData    The stereo UFootageCaptureData asset to scan for candidate frames.
	 * @param BoardConfig    The real chessboard used to record the footage - see FCalibrationBoardConfig.
	 *                       REQUIRED; do NOT guess or pass an empty or symmetrical board.
	 * @param Options        Optional FCalibrationOptions tuning; pass {} for defaults. Only
	 *                       MaximumEdgeBlurPercent and RegionCameraA/B apply here; the other fields are
	 *                       ignored - see FCalibrationOptions.
	 * @return The candidate frame indices and their count on success; otherwise Error.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaHuman|Calibration")
	static UMetaHumanProposeFramesAsyncResult* ProposeCalibrationFrames(
		UFootageCaptureData* CaptureData,
		FCalibrationBoardConfig BoardConfig,
		FCalibrationOptions Options = FCalibrationOptions()
	);
};
