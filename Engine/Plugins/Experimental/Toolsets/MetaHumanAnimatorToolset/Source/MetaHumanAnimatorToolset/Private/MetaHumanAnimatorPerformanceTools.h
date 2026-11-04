// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "MetaHumanAnimatorPerformanceTypes.h"
#include "MetaHumanAnimatorPerformanceTools.generated.h"

class USoundWave;
class UFootageCaptureData;
class UMetaHumanPerformance;
class UMetaHumanPerformanceGenerationAsyncResult;

/**
 * Tools for creating and processing MetaHuman Performance animation from footage and audio.
 *
 * Exposes InspectFootageForPerformance (read-only) and three write verbs:
 * GenerateAnimationFromFootage, GenerateAnimationFromAudio, and ProcessPerformance.
 * Each write verb returns an FMetaHumanPerformanceGenerationResult or a terminal classified error.
 * Solved animation stays in the Performance; ExportPerformanceAnimationSequence creates a standalone UAnimSequence.
 */
UCLASS(BlueprintType, Hidden)
class UMetaHumanAnimatorPerformanceTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Inspect the supplied footage without creating or changing a Performance asset, loading
	 * solve models, or starting processing. Returns observed source facts and capability
	 * availability only; does not return recommendations, rankings, alternatives, or prose
	 * advice. A null or invalid Footage returns [InvalidInput] in the inspection result.
	 * Use this call when you need the actual view indices, source facts, or available solve
	 * capabilities before GenerateAnimationFromFootage; it is informative and is not a required
	 * lifecycle step.
	 *
	 * @param Footage REQUIRED. The supplied UFootageCaptureData asset to inspect.
	 * @return A synchronous FMetaHumanPerformanceFootageInspection containing one facts entry
	 *         per actual view in source order, typed source facts where available, capability
	 *         flags, and a classified error with ErrorCode, ErrorMessage, and NextAction only
	 *         when inspection fails.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"))
	static FMetaHumanPerformanceFootageInspection InspectFootageForPerformance(UFootageCaptureData* Footage);

	/**
	 * Create, configure, and process a UMetaHumanPerformance from the supplied footage. Solved animation stays
	 * in the Performance; no UAnimSequence is created.
	 * After terminal async completion, check Value.AnimationDataStatus and Value.Diagnostics; bSucceeded is not
	 * enough. Produced means solved data exists, not that every requested channel succeeded or a sequence exists.
	 * Report PartiallyProduced as partial, with its quality warnings. If a sequence is the approved deliverable,
	 * export suitable data with ExportPerformanceAnimationSequence, which validates readiness; never after Failed
	 * or NoValidAnimationData.
	 * WORKFLOW: call InspectFootageForPerformance(Footage) first, unless the user already gave
	 * you everything you need. Select InputType from those facts:
	 *   DepthSequenceCount >= 1 && bDepthSolveAvailable -> DepthFootage. Params.Identity REQUIRED.
	 *   Views not empty                                -> MonoFootage. Params.CameraIndex = a
	 *                                                      selected Views[].Index. Face and body
	 *                                                      solving both run WITHOUT an Identity;
	 *                                                      a supplied Identity is ignored.
	 *   bHasAudio, no usable views                     -> Audio.
	 * Copy the inspection's exact FrameRange into Params.ProcessingFrameRange. Set Params.InputType only
	 * when the user explicitly chooses a mode; the model must select a concrete InputType from
	 * InspectFootageForPerformance before calling, and explicit input requests are never silently
	 * changed. If inspection facts require user input, ask the user before calling.
	 * On success, Value.PerformanceAssetPath contains the created asset path.
	 * Not blindly retry-safe after success: reuse the created Performance asset rather than re-running;
	 * retry failures only when recovery guidance indicates it is safe.
	 *
	 * @param Footage REQUIRED. Valid loaded UFootageCaptureData asset to process.
	 * @param Params REQUIRED. See FMetaHumanPerformanceParams.
	 * @param OutputLocation Optional. Pass {} for defaults. See FMetaHumanPerformanceOutputLocation.
	 * @return UMetaHumanPerformanceGenerationAsyncResult resolving to FMetaHumanPerformanceGenerationResult;
	 *         terminal failures carry ErrorCode, ErrorMessage, and NextAction.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"))
	static UMetaHumanPerformanceGenerationAsyncResult* GenerateAnimationFromFootage(UFootageCaptureData* Footage, FMetaHumanPerformanceParams Params, FMetaHumanPerformanceOutputLocation OutputLocation = FMetaHumanPerformanceOutputLocation());

	/**
	 * Create, configure, and process a UMetaHumanPerformance from the supplied sound wave with the offline audio
	 * solver. Solved animation stays in the Performance; no UAnimSequence is created.
	 * After terminal async completion, check Value.AnimationDataStatus and Value.Diagnostics; bSucceeded is not
	 * enough. Produced means solved data exists, not that every requested channel succeeded or a sequence exists.
	 * Report PartiallyProduced as partial, with its quality warnings. If a sequence is the approved deliverable,
	 * export suitable data with ExportPerformanceAnimationSequence, which validates readiness; never after Failed
	 * or NoValidAnimationData.
	 * WORKFLOW: Pass the sound wave asset directly. On success, Value.PerformanceAssetPath
	 * contains the created asset path.
	 * Not blindly retry-safe after success: reuse the created Performance asset rather than re-running;
	 * retry failures only when recovery guidance indicates it is safe.
	 *
	 * @param Audio REQUIRED. Valid loaded USoundWave asset to process into facial animation.
	 * @param Params Optional. Pass {} for defaults. See FMetaHumanPerformanceAudioParams.
	 * @param OutputLocation Optional. Pass {} for defaults. See FMetaHumanPerformanceOutputLocation.
	 * @return UMetaHumanPerformanceGenerationAsyncResult resolving to FMetaHumanPerformanceGenerationResult;
	 *         terminal failures carry ErrorCode, ErrorMessage, and NextAction.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"))
	static UMetaHumanPerformanceGenerationAsyncResult* GenerateAnimationFromAudio(USoundWave* Audio, FMetaHumanPerformanceAudioParams Params = FMetaHumanPerformanceAudioParams(), FMetaHumanPerformanceOutputLocation OutputLocation = FMetaHumanPerformanceOutputLocation());

	/**
	 * Process the supplied existing UMetaHumanPerformance asset in place. Supports both footage-backed and
	 * audio-backed Performance assets. The asset's current configuration is the baseline; Params only changes
	 * explicitly selected values. Pass {} to process it as currently configured. InputType Unknown, Identity nullptr,
	 * CameraIndex INDEX_NONE, an omitted processing range, and empty option lists all preserve the asset's existing
	 * configuration. When processing an Audio-input Performance, FootageCaptureData is not required if the asset has
	 * valid Audio configured.
	 * Returns the processing result for the same asset; creates no new Performance and no UAnimSequence.
	 * After terminal async completion, check Value.AnimationDataStatus and Value.Diagnostics; bSucceeded is not
	 * enough. Produced means solved data exists, not that every requested channel succeeded or a sequence exists.
	 * Report PartiallyProduced as partial, with its quality warnings. If a sequence is the approved deliverable,
	 * export suitable data with ExportPerformanceAnimationSequence, which validates readiness; never after Failed
	 * or NoValidAnimationData.
	 *
	 * @param Performance REQUIRED. The existing UMetaHumanPerformance asset to configure and process. It may be newly
	 *                    authored and never previously processed. It must have valid source data configured (either
	 *                    FootageCaptureData for footage solves, or Audio for audio solves).
	 * @param Params Optional. Explicit fields replace the corresponding asset configuration; omitted values preserve it.
	 *               Conflicting EnableOptions and DisableOptions return [InvalidParams:SolveOptions].
	 * @return A UMetaHumanPerformanceGenerationAsyncResult whose Value references the same Performance asset; terminal
	 *         failures carry ErrorCode, ErrorMessage, and NextAction.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"))
	static UMetaHumanPerformanceGenerationAsyncResult* ProcessPerformance(
		UMetaHumanPerformance* Performance,
		FMetaHumanPerformanceParams Params = FMetaHumanPerformanceParams());
};
