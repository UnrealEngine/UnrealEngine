// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "MetaHumanPerformanceExportUtils.h"

#include "MetaHumanAnimatorExportTools.generated.h"

class UMetaHumanPerformance;
class UAnimSequence;
class UIKRetargeter;

/**
 * Options for ExportPerformanceAnimationSequence. Pass {} to accept every default; do not substitute 0 for an
 * omitted numeric field. Every field is optional. Defaults recreate the editor's Animation Sequence export: saved
 * beside the Performance as AS_<name>, processing range, face curves with head movement, redundant keys
 * collapsed, bound to the default skeleton (face archetype, or the performer skeleton when body is exported).
 */
USTRUCT(BlueprintType)
struct FPerformanceAnimationExportOptions
{
	GENERATED_BODY()

	/** Content folder for the new Animation Sequence, as a long package path such as /Game/Animations. Default: empty, which saves beside the Performance asset itself. Either use the default or ask the user. */
	UPROPERTY()
	FString AssetPath;

	/** Name of the new Animation Sequence asset. Default: empty, which uses AS_ followed by the Performance name. Either use the default or ask the user. Fails AssetExists if the Animation Sequence or, for performer-skeleton body export, its SK_ companion mesh collides; never overwrites or renames. */
	UPROPERTY()
	FString AssetName;

	/** Which frames to bake. Default: ProcessingRange, the frame range the performance was processed on. WholeSequence bakes every frame of the source footage, including frames that were never processed (those bake as empty curve gaps). */
	UPROPERTY()
	EPerformanceExportRange ExportRange = EPerformanceExportRange::ProcessingRange;

	/** Bake solved face blendshape curves. Default: true. Set false only for a body-only bake, together with bExportBody true; face and body cannot both be off (the call fails NothingToExport). A requested face export that fails never silently produces a body-only asset; the call fails instead. */
	UPROPERTY()
	bool bExportFace = true;

	/** Also bake solved body bone tracks. Default: false. Requires the performance to contain processed body data; if body data is missing or the body export fails, the call fails instead of silently producing an asset without body tracks. The first body export onto a skeleton not already registered compatible may show a one-time editor prompt about skeleton compatibility; either answer produces the same animation. */
	UPROPERTY()
	bool bExportBody = false;

	/** Write head movement into the head control curves of the exported sequence. Default: true when the performance has solved head poses. Has no effect when the performance head movement mode is Disabled, or when bExportFace is false (head movement is written by the face pass). When this flag is false (with face on) the head curves are still written but the head-movement switch curve is keyed 0. */
	UPROPERTY()
	bool bEnableHeadMovement = true;

	/** Collapse runs of identical curve keys after baking. Default: true, matching the editor export. Set false only when downstream tooling needs every frame keyed explicitly. */
	UPROPERTY()
	bool bRemoveRedundantCurveKeys = true;

	/** Skeleton or Skeletal Mesh to bind the sequence to. Default: null uses the face archetype for face-only or the performer skeleton for body export. With bExportBody this must be a Skeletal Mesh; a Skeleton fails InvalidTargetSkeleton. Face curves use their names regardless of binding; head movement requires a head bone on the bound skeleton. */
	UPROPERTY()
	TObjectPtr<UObject> TargetSkeletonOrSkeletalMesh = nullptr;

	/** IK Retargeter for body export onto TargetSkeletonOrSkeletalMesh. Default: null loads the body tracker's standard MetaHuman retargeter. Pass your own for other skeletons; failure to resolve one returns MissingBodyRetargeter. Ignored for face-only or performer-skeleton body exports. */
	UPROPERTY()
	TObjectPtr<UIKRetargeter> BodyRetargeter = nullptr;
};

UENUM(BlueprintType)
enum class EPerformanceAnimationExportErrorCode : uint8
{
	/** No error. */
	None,
	/** Performance was null. Pass a valid, loaded asset. */
	InvalidPerformance,
	/** No solved face animation in the export range. Process the performance first. */
	NoProcessedFrames,
	/** bExportBody requested but no solved body. Process body tracking, or retry with bExportBody false. */
	NoBodyData,
	/** Body tracker plugin is not enabled. Enable it, or retry with bExportBody false. */
	BodyTrackerUnavailable,
	/** AssetPath or AssetName is invalid. ErrorMessage names the field. */
	InvalidOutputPath,
	/** Destination occupied by the Animation Sequence or, for performer-skeleton body export, its SK_ companion mesh. Never overwrites or auto-renames. Retry with a different AssetName, or delete the existing destination first. */
	AssetExists,
	/** Default skeleton could not be resolved (face archetype missing, or no body source-mesh shape). Escalate; project content may be incomplete. Distinct from InvalidTargetSkeleton (bad caller target) and MissingBodyRetargeter (no IK asset). */
	MissingTargetSkeleton,
	/** Engine export or post-export verification failed. ErrorMessage has log detail. Nothing was saved. */
	ExportFailed,
	/** Created but could not save. Partial asset deleted; destination empty. Fix the cause and retry unchanged. */
	SaveFailed,
	/** TargetSkeletonOrSkeletalMesh is not a Skeleton or Skeletal Mesh, resolves to no skeleton, or is a Skeleton while bExportBody requires a Skeletal Mesh. ErrorMessage names the case. */
	InvalidTargetSkeleton,
	/** A body retarget was requested but no IK retargeter could be resolved: BodyRetargeter was null and the body tracker's default failed to load. */
	MissingBodyRetargeter,
	/** bExportFace and bExportBody are both false, so nothing would be baked. Set at least one true. */
	NothingToExport
};

USTRUCT(BlueprintType)
struct FPerformanceAnimationExportResult
{
	GENERATED_BODY()

	/** True when the Animation Sequence was created, baked, verified, and saved. False means ErrorCode, ErrorMessage, and NextAction carry the classified failure. */
	UPROPERTY()
	bool bCompleted = false;

	/** Classified failure reason. Branch on this value, not on ErrorMessage text. */
	UPROPERTY()
	EPerformanceAnimationExportErrorCode ErrorCode = EPerformanceAnimationExportErrorCode::None;

	/** Human-readable failure detail: what failed and, when a specific field is at fault, which one. Empty on success. */
	UPROPERTY()
	FString ErrorMessage;

	/** Concrete recovery instruction for the failure. Empty on success. */
	UPROPERTY()
	FString NextAction;

	/** The created Animation Sequence asset. Null on failure. */
	UPROPERTY()
	TObjectPtr<UAnimSequence> AnimationSequence = nullptr;

	/** Authoritative object path read from the created asset. Use this path; do not reconstruct it. Empty on failure. */
	UPROPERTY()
	FString AnimationSequencePath;

	/** Number of frames baked into the sequence. 0 on failure. */
	UPROPERTY()
	int32 ExportedFrameCount = 0;

	/** True when face blendshape curves were baked into the sequence (Options.bExportFace honored and verified). False on a body-only export and on failure. */
	UPROPERTY()
	bool bFaceExported = false;

	/** True when body bone tracks were baked and verified. False when body was not requested or on failure. Performer-skeleton body export also saves a companion SK_<name> mesh; retargeted export does not. */
	UPROPERTY()
	bool bBodyExported = false;
};

/**
 * Editor-only tools that turn a processed MetaHuman Performance into project animation assets.
 * Each verb performs its full operation and resolves the complete result within the same call.
 */
UCLASS(BlueprintType, Hidden)
class UMetaHumanAnimatorExportTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	/**
	 * Creates and saves a new standalone UAnimSequence from a processed Performance. Use it when a sequence is the
	 * requested deliverable, after processing reached terminal completion and Value.AnimationDataStatus and
	 * Value.Diagnostics were checked; never after Failed or NoValidAnimationData. PartiallyProduced data may be
	 * exported if it suits the approved deliverable; report it as partial.
	 * Face curves export by default; set Options.bExportFace false with Options.bExportBody true for body-only; at
	 * least one must be on. With no target, face-only binds Face_Archetype_Skeleton (no rig needed); body needs
	 * processed body data, defaults to the performer skeleton, and a supplied body target must be a Skeletal Mesh.
	 * Saved before return; Result.AnimationSequencePath names it. Requested face or body content never silently
	 * degrades.
	 *
	 * @param Performance REQUIRED. The processed MetaHuman Performance to bake. Must be a valid, loaded asset.
	 * @param Options Destination, content, and optional target-skeleton options. Pass {} for the
	 *                editor-equivalent default export (face curves on); see FPerformanceAnimationExportOptions
	 *                for per-field defaults. Never substitute 0 for an omitted field.
	 * @return The complete outcome; see FPerformanceAnimationExportResult for result fields. ErrorCode is one of:
	 *         InvalidPerformance, NothingToExport, NoProcessedFrames, NoBodyData, BodyTrackerUnavailable,
	 *         InvalidOutputPath, AssetExists, MissingTargetSkeleton, InvalidTargetSkeleton, MissingBodyRetargeter,
	 *         ExportFailed, or SaveFailed. NextAction carries the recovery instruction; SaveFailed leaves the
	 *         destination empty.
	 */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Animator", meta = (AICallable, AIAccessMode = "Write"))
	static FPerformanceAnimationExportResult ExportPerformanceAnimationSequence(UMetaHumanPerformance* Performance, FPerformanceAnimationExportOptions Options = FPerformanceAnimationExportOptions());
};
