// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MetaHumanDepthGeneratorToolTypes.h"

#include "MetaHumanDepthGeneratorTools.generated.h"

class UCameraCalibration;
class UFootageCaptureData;
class UMetaHumanGenerateDepthAsyncResult;

/**
 * Generates per-frame stereo depth for UFootageCaptureData assets.
 *
 * Exposes GenerateFootageDepth. The capture must already have two camera image sequences, and the user
 * must choose the stereo camera calibration asset to reconstruct depth from; this toolset creates neither
 * input. Generating depth creates and assigns new depth assets and does not delete superseded assets.
 */
UCLASS(BlueprintType, Hidden)
class UMetaHumanDepthGeneratorTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	/**
	 * Generate per-frame depth for a stereo UFootageCaptureData capture: reconstruct depth from the two
	 * camera views, write depth EXR frames, create the depth image-sequence and depth camera-calibration
	 * assets, and point the capture asset at them. Use when a downstream step reports that a capture has
	 * no depth.
	 * Returns a pending result immediately and runs the work in the background, so the editor stays
	 * responsive. The user can watch frame-by-frame progress in an editor notification while it runs, and the
	 * operation cannot be cancelled once started. Wait for this call to resolve; it returns the created asset
	 * paths, frame directory, and frame count directly.
	 * Each successful call CREATES a new, uniquely named depth image-sequence asset and a duplicate of the
	 * capture's camera calibration asset, then repoints the capture at both. Nothing is overwritten or
	 * removed; see bReplaceExistingDepth. Because names are made unique automatically, calling this a second
	 * time does NOT re-check or repair the first call - it writes a second full frame set to disk and creates
	 * a second asset. Never re-run to verify; read the paths from the previous call's result.
	 * Takes MINUTES on a full take and is NOT undoable.
	 * Failures carry a classified, [Label]-prefixed reason in the async result's Error string (there is no
	 * separate error-code field); read that string for the exact cause. What to do about each label:
	 *   [NotStereoFootage]         Capture has fewer than two usable camera views - fix the capture asset.
	 *   [FaceTrackerPluginMissing] Required plugin is not enabled in this editor - tell the user.
	 *   [CalibrationMissing]       No calibration supplied - see the CameraCalibration parameter.
	 *   [CalibrationNotStereo]     Supplied calibration has fewer than two cameras - see that parameter.
	 *   [InvalidCaptureData]       Correct the argument the message names, then retry.
	 *   [InvalidOutputPath]        Correct the argument the message names, then retry.
	 *   [InvalidOptions]           Correct the argument the message names, then retry.
	 *   [DepthAlreadyExists]       Capture already has depth - see bReplaceExistingDepth.
	 *   [GenerationInProgress]     A call is already running for this capture - wait for it, do not redispatch.
	 *   [PipelineFailed]           Reconstruction fault named in the message (unreadable source frames,
	 *                              unalignable frame rates); an unchanged retry fails identically.
	 *   [AssetCreationFailed]      Depth was reconstructed but the asset could not be created; the capture is
	 *                              unmodified. Check the content folder is writable and not locked in source
	 *                              control, then retry once.
	 * The first four are permanent for this input on this machine - do not retry them unchanged; fix the
	 * capture asset or the environment, or tell the user.
	 * [PipelineFailed] and [AssetCreationFailed] can occur AFTER frames were written; generated frames are
	 * cleaned up on failure, but a partially created asset is not.
	 *
	 * @param CaptureData             The stereo UFootageCaptureData capture to generate depth for. REQUIRED -
	 *                                pass the asset itself; if you do not know which capture the user means,
	 *                                ask, do not guess. The capture must ALREADY have two camera image
	 *                                sequences with matching frame rate; this tool creates none and fails
	 *                                without doing any work if they are missing ([NotStereoFootage]).
	 * @param CameraCalibration       The stereo camera calibration asset to reconstruct depth from. REQUIRED -
	 *                                never null, and it is the USER'S choice, not yours. Which calibration is
	 *                                correct depends on how the rig was physically calibrated and cannot be
	 *                                inferred from the capture, so do not pick one on your own initiative and
	 *                                do not go looking for candidates unprompted - ask the user which asset to
	 *                                use and pass what they name. If they ask you to find or list the
	 *                                candidates for them, do so and let them choose. Omitting it fails
	 *                                [CalibrationMissing] without doing any work. It must describe at least
	 *                                two cameras, or the call fails [CalibrationNotStereo]. Its cameras are
	 *                                matched to the capture's views by CameraId metadata where that exists and
	 *                                BY POSITION otherwise, so if the calibration was authored for a different
	 *                                capture, confirm its camera order matches this capture's image-sequence
	 *                                order - a mismatch produces wrong depth rather than an error. Supplying it
	 *                                does NOT assign it to the capture - it is only the source the generated
	 *                                depth calibration is derived from.
	 * @param bReplaceExistingDepth   REQUIRED safety decision: permission to repoint this capture's depth and
	 *                                calibration references when it ALREADY has depth. It removes and modifies
	 *                                no asset - the superseded depth and calibration assets stay in the content
	 *                                browser, they are simply no longer referenced by this capture. This applies
	 *                                to any existing depth regardless of what produced it, including depth that
	 *                                came from the capture source itself, so confirm with the user before
	 *                                passing true. When false and the capture already has depth, the call fails
	 *                                [DepthAlreadyExists] before touching any file, asset or capture-data field -
	 *                                nothing was written and nothing was consumed, so re-calling with true is a
	 *                                rational next move once the user agrees. Pass false unless the user has said
	 *                                the existing depth may be superseded.
	 * @param Options                 FMetaHumanDepthGenerationOptions tuning. See that struct and its properties
	 *                                for every field, its default, and when to set it. Pass {} for the
	 *                                recommended path.
	 * @return A pending async result that resolves into THIS call's return. Read Error FIRST: when it is empty,
	 *         Value carries FMetaHumanDepthGenerationResult; when it is non-empty it begins with a bracketed
	 *         reason code and Value is unusable - do not read or report any Value field. On every failure the
	 *         capture asset is left exactly as it was.
	 */
	UFUNCTION(meta = (AICallable), Category = "MetaHuman|Depth")
	static UMetaHumanGenerateDepthAsyncResult* GenerateFootageDepth(
		UFootageCaptureData* CaptureData,
		UCameraCalibration* CameraCalibration,
		bool bReplaceExistingDepth,
		FMetaHumanDepthGenerationOptions Options);
};
