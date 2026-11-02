// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Templates/UniquePtr.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetCore/ToolsetRegistration.h"

#include "MetaHumanAnimatorScriptingExportTypes.h"
#include "MetaHumanAnimatorScriptingPerformanceTypes.h"
#include "MetaHumanAnimatorScriptingTypes.h"

#include "MetaHumanAnimatorScriptingSubsystem.generated.h"

#define UE_API METAHUMANANIMATORSCRIPTING_API

class UAnimSequence;
class UMetaHumanPerformanceProcessingAsyncResult;
class UFootageCaptureData;
class USoundWave;
class UMetaHumanPerformance;

/**
 * Edits and inspects MetaHuman Animator assets: MetaHuman Performances, which solve facial (and body) animation from
 * footage or audio with an Identity, and export it.
 *
 * Performance frames are animation frame indices, as UMetaHumanPerformance::GetAnimationData counts them: 0 is the
 * first frame of the Performance's animation.
 *
 * Every change is one undo step unless its function says otherwise. Assets are not saved, except where a function
 * says so. The Performance pipeline functions return a result that completes with their value, or with a single
 * classified "[Label] condition recovery" error. The other functions raise, with a message starting with
 * "[Code:Argument]".
 *
 * Every function is both PythonCallable and an MCP tool (AICallable), registered with the toolset registry when it is loaded.
 */
UCLASS(MinimalAPI)
class UMetaHumanAnimatorScriptingSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:

	// UEditorSubsystem
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;

	// IToolsetProvider
	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;

	// Performance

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
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "MetaHuman Animator|Performance")
	UE_API FMetaHumanPerformanceFootageInspection InspectFootageForPerformance(UFootageCaptureData* Footage);

	/**
	 * Create, configure, and process a UMetaHumanPerformance from the supplied footage. Solved animation stays
	 * in the Performance; no UAnimSequence is created.
	 * After the result completes without an error, check Value.AnimationDataStatus and Value.Diagnostics.
	 * Produced means solved data exists, not that every requested channel succeeded or a sequence exists.
	 * Report PartiallyProduced as partial, with its quality warnings. If a sequence is the approved deliverable,
	 * export suitable data with ExportPerformanceAnimationSequence, which validates readiness; never after an error
	 * or NoValidAnimationData.
	 * WORKFLOW: call InspectFootageForPerformance(Footage) first, unless the user already gave
	 * you everything you need. Select InputType from those facts:
	 *   DepthSequenceCount >= 1 && bDepthSolveAvailable -> DepthFootage. Params.Identity REQUIRED; Params.CameraIndex as for MonoFootage.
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
	 * @param OutputLocation Optional. Pass {} for defaults. See FMetaHumanAnimatorOutputLocation.
	 * @return UMetaHumanPerformanceProcessingAsyncResult resolving to FMetaHumanPerformanceGenerationResult;
	 *         GetProgress() reports the processing and Cancel() stops it. A failure, including a pipeline that failed
	 *         or was canceled, completes it with a classified "[Label] detail next-action" error instead; see
	 *         EMetaHumanPerformanceErrorCode.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "MetaHuman Animator|Performance")
	UE_API UMetaHumanPerformanceProcessingAsyncResult* GenerateAnimationFromFootage(UFootageCaptureData* Footage, FMetaHumanPerformanceParams Params, FMetaHumanAnimatorOutputLocation OutputLocation = FMetaHumanAnimatorOutputLocation());

	/**
	 * Create, configure, and process a UMetaHumanPerformance from the supplied sound wave with the offline audio
	 * solver. Solved animation stays in the Performance; no UAnimSequence is created.
	 * After the result completes without an error, check Value.AnimationDataStatus and Value.Diagnostics.
	 * Produced means solved data exists, not that every requested channel succeeded or a sequence exists.
	 * Report PartiallyProduced as partial, with its quality warnings. If a sequence is the approved deliverable,
	 * export suitable data with ExportPerformanceAnimationSequence, which validates readiness; never after an error
	 * or NoValidAnimationData.
	 * WORKFLOW: Pass the sound wave asset directly. On success, Value.PerformanceAssetPath
	 * contains the created asset path.
	 * Not blindly retry-safe after success: reuse the created Performance asset rather than re-running;
	 * retry failures only when recovery guidance indicates it is safe.
	 *
	 * @param Audio REQUIRED. Valid loaded USoundWave asset to process into facial animation.
	 * @param Params Optional. Pass {} for defaults. See FMetaHumanPerformanceAudioParams.
	 * @param OutputLocation Optional. Pass {} for defaults. See FMetaHumanAnimatorOutputLocation.
	 * @return UMetaHumanPerformanceProcessingAsyncResult resolving to FMetaHumanPerformanceGenerationResult;
	 *         GetProgress() reports the processing and Cancel() stops it. A failure, including a pipeline that failed
	 *         or was canceled, completes it with a classified "[Label] detail next-action" error instead; see
	 *         EMetaHumanPerformanceErrorCode.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "MetaHuman Animator|Performance")
	UE_API UMetaHumanPerformanceProcessingAsyncResult* GenerateAnimationFromAudio(USoundWave* Audio, FMetaHumanPerformanceAudioParams Params = FMetaHumanPerformanceAudioParams(), FMetaHumanAnimatorOutputLocation OutputLocation = FMetaHumanAnimatorOutputLocation());

	/**
	 * Process the supplied existing UMetaHumanPerformance asset in place. Supports both footage-backed and
	 * audio-backed Performance assets. The asset's current configuration is the baseline; Params only changes
	 * explicitly selected values. Pass {} to process it as currently configured. InputType Unknown, Identity nullptr,
	 * CameraIndex INDEX_NONE, an omitted processing range, and empty option lists all preserve the asset's existing
	 * configuration. When processing an Audio-input Performance, FootageCaptureData is not required if the asset has
	 * valid Audio configured.
	 * Returns the processing result for the same asset; creates no new Performance and no UAnimSequence.
	 * After the result completes without an error, check Value.AnimationDataStatus and Value.Diagnostics.
	 * Produced means solved data exists, not that every requested channel succeeded or a sequence exists.
	 * Report PartiallyProduced as partial, with its quality warnings. If a sequence is the approved deliverable,
	 * export suitable data with ExportPerformanceAnimationSequence, which validates readiness; never after an error
	 * or NoValidAnimationData.
	 *
	 * @param Performance REQUIRED. The existing UMetaHumanPerformance asset to configure and process. It may be newly
	 *                    authored and never previously processed. It must have valid source data configured (either
	 *                    FootageCaptureData for footage solves, or Audio for audio solves).
	 * @param Params Optional. Explicit fields replace the corresponding asset configuration; omitted values preserve it.
	 *               Conflicting EnableOptions and DisableOptions return [InvalidParams:SolveOptions].
	 * @return A UMetaHumanPerformanceProcessingAsyncResult whose Value references the same Performance asset;
	 *         GetProgress() reports the processing and Cancel() stops it. A failure, including a pipeline that failed
	 *         or was canceled, completes it with a classified "[Label] detail next-action" error instead; see
	 *         EMetaHumanPerformanceErrorCode.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "MetaHuman Animator|Performance")
	UE_API UMetaHumanPerformanceProcessingAsyncResult* ProcessPerformance(
		UMetaHumanPerformance* Performance,
		FMetaHumanPerformanceParams Params = FMetaHumanPerformanceParams());

	/**
	 * Creates and saves a new standalone UAnimSequence from a processed Performance. Use it when a sequence is the
	 * requested deliverable, after processing reached terminal completion and Value.AnimationDataStatus and
	 * Value.Diagnostics were checked; never after an error or NoValidAnimationData. PartiallyProduced data may be
	 * exported if it suits the approved deliverable; report it as partial.
	 * Face curves export by default; set Options.bExportFace false with Options.bExportBody true for body-only; at
	 * least one must be on. With no target, face-only binds Face_Archetype_Skeleton (no rig needed); body needs
	 * processed body data, defaults to the performer skeleton, and a supplied body target must be a Skeletal Mesh.
	 * Saved before return; Result.AnimationSequencePath names it. Requested face or body content never silently
	 * degrades.
	 *
	 * @param Performance REQUIRED. The processed MetaHuman Performance to bake. Must be a valid, loaded asset.
	 * @param Options Destination, content, and optional target-skeleton options. Pass {} for the
	 *                editor-equivalent default export (face curves on); see FMetaHumanPerformanceAnimationExportOptions
	 *                for per-field defaults. Never substitute 0 for an omitted field.
	 * @return The complete outcome; see FMetaHumanPerformanceAnimationExportResult for result fields. ErrorCode is one of:
	 *         InvalidPerformance, NothingToExport, NoProcessedFrames, NoBodyData, BodyTrackerUnavailable,
	 *         InvalidOutputPath, AssetExists, MissingTargetSkeleton, InvalidTargetSkeleton, MissingBodyRetargeter,
	 *         ExportFailed, or SaveFailed. NextAction carries the recovery instruction; SaveFailed leaves the
	 *         destination empty.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "MetaHuman Animator|Performance")
	UE_API FMetaHumanPerformanceAnimationExportResult ExportPerformanceAnimationSequence(UMetaHumanPerformance* Performance, FMetaHumanPerformanceAnimationExportOptions Options = FMetaHumanPerformanceAnimationExportOptions());

	/**
	 * Whether a Performance can be processed now and, if not, why: the first unmet requirement, as the Performance
	 * editor's Process button tooltip says it.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "MetaHuman Animator|Performance")
	UE_API FMetaHumanPerformanceProcessingReadiness GetProcessingReadiness(UMetaHumanPerformance* Performance);

	/**
	 * The solved head pose of each frame in [StartFrame, EndFrame).
	 * @param StartFrame First frame, from 0.
	 * @param EndFrame Frame after the last one; -1 for the end of the animation. Ask for the range you need: a take has
	 *        one entry per frame.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "MetaHuman Animator|Performance")
	UE_API TArray<FMetaHumanPerformanceHeadPose> GetHeadPoses(UMetaHumanPerformance* Performance, int32 StartFrame, int32 EndFrame);

	/** What the Performance can export now: animation, head movement and the Level Sequence tracks. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "MetaHuman Animator|Performance")
	UE_API FMetaHumanPerformanceExportCapabilities GetExportCapabilities(UMetaHumanPerformance* Performance);

	/** The names of the face animation curves the Performance solved, sorted. Empty when it has no face animation. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "MetaHuman Animator|Performance")
	UE_API TArray<FString> GetAnimationCurveNames(UMetaHumanPerformance* Performance);

	/**
	 * The face animation curves of the Performance that a target skeleton lacks, sorted: an Animation Sequence export to
	 * that skeleton drops them. Empty when the skeleton has them all, or the Performance has no face animation.
	 * @param TargetSkeletonOrSkeletalMesh A Skeleton, or a Skeletal Mesh whose skeleton to check, as the export's target.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "MetaHuman Animator|Performance")
	UE_API TArray<FString> GetCurvesMissingFromSkeleton(UMetaHumanPerformance* Performance, UObject* TargetSkeletonOrSkeletalMesh);

private:

	TUniquePtr<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
};

#undef UE_API
