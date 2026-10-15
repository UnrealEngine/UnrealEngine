// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MetaHumanDepthGeneratorToolTypes.h"

#include "MetaHumanDepthGeneratorTools.generated.h"

class UCameraCalibration;
class UFootageCaptureData;
class UMetaHumanGenerateDepthAsyncResult;

/** Generates per-frame stereo depth for UFootageCaptureData assets. */
UCLASS(BlueprintType, Hidden)
class UMetaHumanDepthGeneratorTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	/**
	 * Generate depth frames and assign the resulting depth assets to the supplied capture. The capture must
	 * already contain two camera image sequences; the user must choose the stereo calibration asset. Use when
	 * a downstream step reports that a capture has no depth. Wait for this call to resolve; it returns the created asset
	 * paths, frame directory, and frame count directly.
	 * Each successful call CREATES a new, uniquely named depth image-sequence asset and a duplicate of the
	 * capture's camera calibration asset, then repoints the capture at both. Nothing is overwritten or
	 * removed; see bReplaceExistingDepth. Because names are made unique automatically, calling this a second
	 * time does NOT re-check or repair the first call - it writes a second full frame set to disk and creates
	 * a second asset. Never re-run to verify; read the paths from the previous call's result.
	 * Failures carry a classified [Label]-prefixed reason in the async result's Error string. Read that
	 * string for the exact cause and follow this guidance:
	 *   [NotStereoFootage] Fix the capture's camera views; do not retry unchanged.
	 *   [FaceTrackerPluginMissing] Enable the required plugin.
	 *   [CalibrationMissing] Supply a stereo calibration.
	 *   [CalibrationNotStereo] Supply a calibration describing at least two cameras.
	 *   [InvalidCaptureData] [InvalidOutputPath] [InvalidOptions] Fix the named argument.
	 *   [DepthAlreadyExists] Obtain approval before passing bReplaceExistingDepth=true.
	 *   [GenerationInProgress] Wait for the existing call; do not redispatch.
	 *   [Canceled] The user canceled before completion; generated incomplete frame output was cleaned up. Do not retry unless asked.
	 *   [PipelineFailed] Inspect the named reconstruction fault; an unchanged retry will fail.
	 *   [AssetCreationFailed] Fix the content-folder permissions or source-control lock, then retry once.
	 * 
	 * The first four labels are permanent for the current input or environment. PipelineFailed and
	 * AssetCreationFailed may occur after frames are written: generated frames are cleaned up, but a
	 * partially created asset may remain.
	 *
	 * @param CaptureData             REQUIRED stereo UFootageCaptureData asset. Pass the asset itself; do not
	 *                                guess if the user's intended capture is ambiguous. It must already contain
	 *                                two camera image sequences with matching frame rate.
	 * @param CameraCalibration       REQUIRED stereo calibration asset. It is the user's choice; do not guess
	 *                                or search for candidates unless asked. Omitting it fails [CalibrationMissing].
	 *                                It must describe at least two cameras, or the call fails
	 *                                [CalibrationNotStereo]. Cameras match by CameraId metadata where available,
	 *                                otherwise by position. Confirm the calibration's camera order matches this
	 *                                capture: a mismatch can produce wrong depth without an error. This asset
	 *                                is only the source for the generated calibration and is not assigned to the
	 *                                capture.
	 * @param bReplaceExistingDepth   REQUIRED safety decision. Pass false unless the user explicitly approves
	 *                                superseding existing depth. When false and depth already exists, the call
	 *                                fails [DepthAlreadyExists] before writing files, assets, or capture data.
	 *                                When true, only the capture's references change; superseded assets remain in
	 *                                the content browser.
	 * @param Options                 Optional tuning. Pass {} for the documented defaults; see
	 *                                FMetaHumanDepthGenerationOptions for field constraints, defaults, path
	 *                                semantics, and save behavior.
	 * @return A pending async result that resolves into THIS call's return. Read Error FIRST: when empty, Value
	 *         carries FMetaHumanDepthGenerationResult; when non-empty, it begins with a bracketed reason code
	 *         and Value is unusable. On every failure the capture asset is left exactly as it was.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MetaHuman|Depth")
	static UMetaHumanGenerateDepthAsyncResult* GenerateFootageDepth(
		UFootageCaptureData* CaptureData,
		UCameraCalibration* CameraCalibration,
		bool bReplaceExistingDepth,
		FMetaHumanDepthGenerationOptions Options = FMetaHumanDepthGenerationOptions());
};
