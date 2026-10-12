// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "MetaHumanAnimatorIdentityTypes.h"
#include "MetaHumanAnimatorIdentityTools.generated.h"

class UFootageCaptureData;
class UMetaHumanIdentity;
class UMetaHumanIdentityMutationAsyncResult;
class UMetaHumanIdentityPreparationResult;
class UMetaHumanIdentityRigAsyncResult;
class UMetaHumanIdentityFrameAsyncResult;

/**
 * Build a MetaHuman Identity: the rigged, solver-ready head asset that a MetaHuman Performance is driven against.
 *
 * Building an identity is a pipeline, not a single call, and every verb here is one stage of it. Create the identity
 * from footage, promote and track at least one neutral frame, conform the face,
 * generate the rig, then prepare it for MetaHuman Performance. Teeth fitting is optional and runs automatically during
 * rig generation.
 *
 * Preparing for performance must come last. It trains solvers against the rig's current DNA, and both GenerateIdentityRig
 * and FitIdentityTeeth rewrite that DNA, which discards the solvers and undoes performance readiness. If either is called
 * afterwards, call PrepareIdentityForPerformance again.
 *
 * Every successful call returns a GateLedger recomputed from the asset itself. Read it to choose the next verb: each
 * unsatisfied gate names its own first unmet precondition and the exact verb that clears it. Because the ledger is
 * derived rather than remembered, an identity part-built by a previous session or by the editor UI can be resumed.
 * Nothing here claims a stage is complete without a gate saying so. A successful mutation returns the identity and its
 * asset path alongside that ledger, and every failure is reported as a single classified bracketed error naming the
 * failing condition and the recovery action.
 *
 * GenerateIdentityRig and PrepareIdentityForPerformance complete asynchronously. Each tool call waits for its final
 * result; no second status call is needed.
 */
UCLASS(BlueprintType, Hidden)
class UMetaHumanAnimatorIdentityTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Create a MetaHuman Identity from footage by creating a new Identity asset with its Face component and Neutral pose.
	 * The returned Identity reference feeds the next pipeline verb. WORKFLOW: the entry point for footage-sourced
	 * identities. An existing asset is never overwritten.
	 * @param CaptureData REQUIRED. The footage containing the source imagery. A null, invalid, or unverifiable asset is rejected.
	 * @param bAddTeethPose Default false. If true, also create a Teeth pose. Request it only when the footage contains usable teeth imagery; TeethReady remains an explicitly reported gate either way.
	 * @param PackagePath Default empty, meaning the folder holding the supplied footage. Pass a content folder such as /Game/MetaHumans to choose the destination. Do not invent a folder the user did not ask for; leave it empty instead. An unmountable or malformed path is rejected with [InvalidParams:PackagePath].
	 * @param AssetName Default empty, meaning a name derived from the footage asset, with a numeric suffix added if that name is taken. Pass a name only when the user asked for one: a supplied name is treated as exact, so it is rejected with [InvalidParams:AssetNameInUse] rather than silently renamed if something already occupies it.
	 * @return An async result whose Value carries the created Identity for the next verb.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"))
	static UMetaHumanIdentityMutationAsyncResult* CreateIdentityFromFootage(UFootageCaptureData* CaptureData, bool bAddTeethPose, const FString& PackagePath, const FString& AssetName);

	/**
	 * Add a Teeth pose to an existing MetaHuman Identity, enabling teeth frame tracking and teeth fitting.
	 *
	 * WORKFLOW: Call when an identity was created without a teeth pose but teeth fitting is now required.
	 * Promote and track teeth frames, then call FitIdentityTeeth before preparing for performance.
	 *
	 * The teeth pose inherits its source footage and camera view from the identity's Neutral pose. When the
	 * Neutral camera is empty, the footage's first camera view is used.
	 *
	 * An identity can hold at most one Teeth pose; duplicate calls fail with [InvalidState:TeethPoseAlreadyExists].
	 *
	 * @param Identity REQUIRED. The identity to add the teeth pose to. Must have an existing Face component.
	 * @return An async result whose Value carries the updated Identity and post-mutation GateLedger, or a classified error. An already-open Identity editor does not show the new pose until it is reopened.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"))
	static UMetaHumanIdentityMutationAsyncResult* AddIdentityTeethPose(UMetaHumanIdentity* Identity);

	/**
	 * Promote one footage frame on an existing MetaHuman Identity and track its facial contours so the frame can contribute
	 * to the face solve. The promoted frame will be used to solve. WORKFLOW: call this after creating the identity from footage and before conforming the face. The
	 * neutral pose needs at least one tracked frame before it can be solved, and exactly one promoted frame should be
	 * marked as the front view. Read the returned GateLedger to decide whether to promote more frames or move on to the
	 * solve. If the requested frame is already promoted on the specified pose, the call is rejected with
	 * [InvalidState:FrameAlreadyPromoted] to prevent creating duplicate frames. Tracking runs automatically within this call,
	 * so do not call it a second time on the same frame.
	 *
	 * Tracking runs on the calling thread, so the editor is unresponsive until the call returns.
	 * @param Identity REQUIRED. The identity to promote the frame on. It must already have a Face component and a footage-backed pose.
	 * @param PoseType REQUIRED. The pose the frame belongs to. Use Neutral for the primary face solve; Teeth is valid only when the identity has a teeth pose. Invalid and Custom are rejected.
	 * @param FrameNumber REQUIRED. The source footage frame number to promote. The user supplies it; do not guess. An out-of-range, depth-less, or excluded frame is rejected with a named error.
	 * @param bIsFrontView REQUIRED. True when this frame is the frontal view. Frontal ordering affects solve quality, so a wrong choice yields a poor solve rather than an error. Ask the user when it is not stated.
	 * @param Options Optional. Pass {} for defaults. See FFrameTrackingOutputOptions for every field and its default; never substitute 0 for an omitted numeric field.
	 * @return An async result whose Value reports the promoted frame index, whether valid contour data was produced, and the reason for each optional output. Rejected preconditions leave the identity unchanged.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"))
	static UMetaHumanIdentityFrameAsyncResult* PromoteAndTrackFrame(UMetaHumanIdentity* Identity, EIdentityPoseType PoseType, int32 FrameNumber, bool bIsFrontView, FFrameTrackingOutputOptions Options);

	/**
	 * Solve the MetaHuman Identity's face by fitting the template mesh to the tracked neutral frames.
	 *
	 * The solve runs on the calling thread and takes tens of seconds, during which the editor is unresponsive.
	 *
	 * @param Identity REQUIRED. The identity to solve. Its Face component must pass the engine's CanConform() prerequisites including its neutral pose 
	 * must already have a promoted frame with valid tracked contour data, otherwise the call is rejected with [InvalidState:NotReadyToConform].
	 * @return An async result whose Value sets Warning when the solve succeeded but reported a non-fatal condition.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"))
	static UMetaHumanIdentityMutationAsyncResult* ConformIdentityFace(UMetaHumanIdentity* Identity);

	/**
	 * Generate the facial rig for a conformed MetaHuman Identity using the AutoRig cloud service.
	 *
	 * This verb consumes an external cloud service and its quota, and it requires the user to already be logged in to the
	 * MetaHuman service in the editor; the caller cannot log in on the user's behalf. It is the only identity verb whose
	 * work happens off this machine, so it can take minutes and can fail for reasons unrelated to the asset.
	 *
	 * When the identity has a teeth pose with valid tracked data, teeth are fitted automatically once the rig arrives,
	 * matching what the MetaHuman Identity editor does. FitIdentityTeeth is therefore normally unnecessary after this call.
	 *
	 * @param Identity REQUIRED. The identity to rig. Its face must already be conformed, otherwise the call is rejected
	 * with [InvalidState:NotConformed].
	 * @return An async result whose Value carries the rigged identity and the recomputed GateLedger.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"))
	static UMetaHumanIdentityRigAsyncResult* GenerateIdentityRig(UMetaHumanIdentity* Identity);

	/**
	 * Fit the teeth of a rigged MetaHuman Identity to produce its final DNA. WORKFLOW: this normally runs automatically as
	 * part of GenerateIdentityRig, so call it only to re-fit after changing the teeth pose or its tracked frames, or when
	 * the rig was generated without a teeth pose that was added afterwards. Calling it again is safe and simply recomputes
	 * the final DNA.
	 *
	 * This rewrites the identity's DNA, which discards any predictive solvers already trained against the previous DNA. If
	 * the identity was already prepared for performance, this undoes that and PrepareIdentityForPerformance must be run
	 * again; the returned GateLedger will show PerformanceReady no longer satisfied.
	 *
	 * @param Identity REQUIRED. The identity whose teeth should be fitted. It must already have a generated rig and a teeth
	 * pose with valid tracked data, otherwise the call is rejected with [InvalidState:CannotFitTeeth].
	 * @return An async result whose Value sets Warning when the fit succeeded but reported a non-fatal condition.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"))
	static UMetaHumanIdentityMutationAsyncResult* FitIdentityTeeth(UMetaHumanIdentity* Identity);

	/**
	 * Train the predictive solvers a rigged MetaHuman Identity needs before it can drive a MetaHuman Performance. WORKFLOW:
	 * this is the last stage. Run it after the rig and after any teeth fitting, both of which discard trained solvers.
	 *
	 * Training runs locally in the background and can take several minutes. The editor remains usable and shows a
	 * progress notification with a Cancel button. Success is returned only after training finishes and its results are
	 * applied. Cancellation returns [Canceled] without applying the trained results.
	 *
	 * @param Identity REQUIRED. The identity to prepare. It must already have a generated rig, otherwise the call is
	 * rejected with [InvalidState:NotAutoRigged].
	 * @return An async result whose Value carries the identity and the recomputed gate ledger.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"))
	static UMetaHumanIdentityPreparationResult* PrepareIdentityForPerformance(UMetaHumanIdentity* Identity);

	/**
	 * Report where an existing MetaHuman Identity stands in the pipeline without changing it. WORKFLOW: call this when
	 * resuming an identity this session did not build, to find the next verb. Do not call it after a mutation, because
	 * that call already returned the same ledger.
	 *
	 * This is the only verb here that returns its payload directly rather than through an async result, because it only
	 * reads flags and counts already in memory. It decodes no footage and touches no cloud service.
	 *
	 * @param Identity REQUIRED. The identity to inspect. It is not modified. A null or pending-destruction asset is rejected with [InvalidParams:Identity].
	 * @return The gate ledger, what the face was built from, and a per-pose promoted and tracked frame count. Failure is raised on the call itself, never as a field of this payload.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"))
	static FIdentityInspectionResult InspectIdentity(UMetaHumanIdentity* Identity);
};
