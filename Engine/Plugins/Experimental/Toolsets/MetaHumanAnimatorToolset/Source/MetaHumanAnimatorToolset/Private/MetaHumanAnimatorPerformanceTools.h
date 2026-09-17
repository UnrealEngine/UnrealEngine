// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "MetaHumanAnimatorPerformanceTypes.h"
#include "MetaHumanAnimatorPerformanceTools.generated.h"

class UFootageCaptureData;
class UMetaHumanPerformance;
class UMetaHumanPerformanceGenerationAsyncResult;

/**
 * Tools for creating and processing MetaHuman Performance animation from footage.
 *
 * Exposes InspectFootageForPerformance (read-only) and two long-running write verbs,
 * GenerateAnimationFromFootage and ProcessPerformance. Both write verbs return a
 * UMetaHumanPerformanceGenerationAsyncResult that resolves - in this same model call - into
 * either the complete FMetaHumanPerformanceGenerationResult or a terminal classified error.
 *
 * Processing succeeding is not the same as the footage being clean: on a successful run, always
 * read Value.Diagnostics before reporting success to the user - it is only present when
 * bSucceeded=true. Report a non-empty Diagnostics.Summary or bDepthDiagnosticsIndicateIssue=true;
 * bSucceeded=true or AnimationDataStatus=Produced alone does not prove the footage was clean.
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
	 * Create, configure, process, and return the complete Performance animation result for the
	 * supplied footage.
	 * WORKFLOW: call InspectFootageForPerformance(Footage) first, unless the user already gave
	 * you everything you need. Select InputType from those facts:
	 *   DepthSequenceCount >= 2 && bDepthSolveAvailable -> DepthFootage. Params.Identity REQUIRED.
	 *   Views not empty                                -> MonoFootage. Params.CameraIndex = a
	 *                                                      selected Views[].Index. Face and body
	 *                                                      solving both run WITHOUT an Identity;
	 *                                                      a supplied Identity is ignored.
	 *   bHasAudio, no usable views                     -> Audio.
	 * Copy the inspection's exact FrameRange into Params.ProcessingFrameRange (same half-open
	 * convention; see that field for bounds/defaults/rejection rules). Set Params.InputType only
	 * when the user explicitly chooses a mode; the model must select a concrete InputType from
	 * InspectFootageForPerformance before calling, and explicit input requests are never silently
	 * changed. If inspection facts require user input, ask the user before calling.
	 * OutputLocation controls the generated asset destination; see FMetaHumanPerformanceOutputLocation
	 * for defaults and collision behavior. On success, PerformanceAssetPath contains the actual
	 * created object path.
	 * Not blindly retry-safe after success: use the returned Performance path rather than
	 * invoking again, and retry a failure only when its classified recovery text says it is
	 * safe.
	 *
	 * @param Footage REQUIRED. The UFootageCaptureData asset to process. Pass the explicit target.
	 * @param Params REQUIRED after InspectFootageForPerformance. Copy the inspection's exact
	 *               FrameRange into ProcessingFrameRange before calling; use the selected view
	 *               Index as CameraIndex when applicable. Other fields may use their documented
	 *               defaults. See FMetaHumanPerformanceParams for defaults and
	 *               baseline-preserving option semantics.
	 * @param OutputLocation Optional. Pass a default-constructed object to use the canonical
	 *                        destination. See FMetaHumanPerformanceOutputLocation for defaults
	 *                        and collision behavior.
	 * @return A UMetaHumanPerformanceGenerationAsyncResult whose Value is the complete
	 *         FMetaHumanPerformanceGenerationResult; terminal failures carry a stable ErrorCode,
	 *         ErrorMessage, and NextAction.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"))
	static UMetaHumanPerformanceGenerationAsyncResult* GenerateAnimationFromFootage(UFootageCaptureData* Footage, FMetaHumanPerformanceParams Params, FMetaHumanPerformanceOutputLocation OutputLocation);

	/**
	 * Process the supplied existing UMetaHumanPerformance asset in place. The asset's current
	 * configuration is the baseline; Params only changes explicitly selected values. Pass {} to
	 * process it as currently configured. InputType Unknown, Identity nullptr, CameraIndex
	 * INDEX_NONE, an omitted processing range, and empty option lists all preserve the asset's
	 * existing configuration. The model or user must decide any required Identity or camera
	 * before calling.
	 * This verb does not create or register a new Performance asset; it returns the complete
	 * asynchronous result for the same asset.
	 *
	 * @param Performance REQUIRED. The existing UMetaHumanPerformance asset to configure and
	 *                    process. It may be newly authored and never previously processed. It
	 *                    must have valid source data configured.
	 * @param Params Optional. Explicit fields replace the corresponding asset configuration;
	 *               omitted values preserve it. Conflicting EnableOptions and DisableOptions
	 *               return [InvalidParams].
	 * @return A UMetaHumanPerformanceGenerationAsyncResult whose Value references the same
	 *         Performance asset; terminal failures carry ErrorCode, ErrorMessage, and NextAction.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"))
	static UMetaHumanPerformanceGenerationAsyncResult* ProcessPerformance(UMetaHumanPerformance* Performance, FMetaHumanPerformanceParams Params);
};
