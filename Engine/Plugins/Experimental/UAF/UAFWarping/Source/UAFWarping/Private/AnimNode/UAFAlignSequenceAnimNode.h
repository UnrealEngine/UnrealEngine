// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimSequence.h"
#include "BindableValue/UAFBindableTypes.h"
#include "CoreMinimal.h"
#include "UAF/AbstractSkeleton/LabelBinding.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodeCore/IUAFNodeComponentCache.h"
#include "UAF/Attributes/AttributeTypedSet.h"
#include "UAF/PoseAttribute/UAFPoseAttributeRequest.h"
#include "UAF/PoseAttribute/UAFPoseAttributeRequestComponent.h"
#include "UAF/Notify/UAFSpawnModifierNotifyState.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"

#include "UAFAlignSequenceAnimNode.generated.h"

namespace UE::UAF
{

// @todo: this is a temporary UAnimNotifyState used by FUAFAlignSequenceAnimNode to perform warp alignment until we natively support notify states spawning nodes in UAF
UCLASS(Experimental, MinimalAPI, meta = (DisplayName = "UAFWarping: Align Sequence (Experimental)"))
class UNotifyState_UAFAlignSequence : public UAnimNotifyState
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = TargetTransform)
	FBoneReference AlignBone;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform RootBoneTransform;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform AlignBoneTransform;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform AlignBoneTransformOffset;
};

// @todo: this is a temporary FUAFAnimOp used by FUAFAlignSequenceAnimNode to perform warp alignment until we natively support notify states spawning nodes in UAF
USTRUCT(Experimental)
struct FUAFAlignSequencePostAnimOp : public FUAFAnimOp
{
	GENERATED_BODY()
	UAF_DECLARE_ANIMOP(FUAFAlignSequencePostAnimOp)

	FUAFAlignSequencePostAnimOp();

	virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

	// Unbound bone-transform value holding the align bone's window-end transform relative to the
	// source's current root-motion frame, published from this node's FUAFBoneAttributeRequest.
	// Absent value = align the root instead (see below).
	FName TargetPoseName;

	// Unbound transform value holding the root-motion delta to the window end, published from
	// this node's FUAFRootMotionDeltaRequest. Used when no align bone is authored.
	FName RemainingRootMotionName;

	FTransform RootBoneTransform = FTransform::Identity;
	FTransform AlignBoneTransform = FTransform::Identity;

	float AccumulatedTime = 0.f;
	float StartTime = 0.f;
	float EndTime = 0.f;

	// Whether the node found an active alignment window this update.
	bool bWindowActive = false;
};

// @todo: this is a temporary FUAFModifierAnimNodeDesc used to create a FUAFAlignSequenceAnimNode until we natively support notify states spawning nodes in UAF
USTRUCT(Experimental, DisplayName = "Align Sequence")
struct FUAFAlignSequenceAnimNodeDesc : public FUAFModifierAnimNodeDesc
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Layer|BlendSettings")
	FBindableObject Sequence = FBindableObject(UAnimSequence::StaticClass());

	// Constants baked by UUAFAlignSequenceNotifyState when this desc is spawned by a notify;
	// bNotifySpawned selects that code path on the node.

	UPROPERTY()
	bool bNotifySpawned = false;

	UPROPERTY()
	float SpanStartTime = 0.f;

	UPROPERTY()
	float SpanEndTime = 0.f;

	UPROPERTY()
	FUAFBoneTransformLabelBinding SpawnAlignBoneLabel;

	UPROPERTY()
	FBindableTransform SpawnRootBoneTransform;

	UPROPERTY()
	FBindableTransform SpawnAlignBoneTransform;

	UPROPERTY()
	FBindableTransform SpawnAlignBoneTransformOffset;

	// FUAFAnimNodeData impl
	virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
};

/** Warp-alignment modifier node. Requests the window-end target pose (and remaining root
 *  motion) from whatever source produces the pose - sequence player, blend, or generator -
 *  via the pose-attribute request system; its op consumes the published results. */
struct FUAFAlignSequenceAnimNode
	: FUAFModifierAnimNode
	, IUAFNodeComponentCaches<FUAFPoseAttributeRequestComponent>
{
	using DescType = FUAFAlignSequenceAnimNodeDesc;

	FUAFAlignSequenceAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFAlignSequenceAnimNodeDesc& InData);

	virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
	virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
	virtual FString GetDebugName() const override;
	virtual UStruct* GetDebugStruct() const override;
#endif

private:
	// Notify-spawned path: window bounds come from desc constants, time from the child subtree
	// (the injection chain nests us above the site's Base). Runs in PreUpdate for the structural
	// request reconcile and again in PostUpdate for fresh op params + range write-through.
	void UpdateFromNotifySpawn(FUAFAnimGraphUpdateContext& Context);

	// Graph-authored (legacy marker) path: window bounds come from a notify scan of the child
	// sequence. Runs in PostUpdate only; the window state it caches is consumed by the next
	// PreUpdate's request reconcile.
	void PostUpdateFromChildTimeline(FUAFAnimGraphUpdateContext& Context);

	// Structural reconcile of this node's registered requests (scoping its subtree) against the
	// current window state: add at window start, remove at window end (the RAII owner backstops
	// removal when the node is pruned). Runs in PreUpdate, so fulfilling sources below us see
	// registrations the same frame they refresh.
	void UpdatePoseAttributeRequests();

	// Writes the shrinking sample range through to the registered requests. Runs in PostUpdate -
	// the range is time-derived and eval-consumed, so it must be encoded against the
	// post-advance timeline (PreUpdate's pre-advance read would overshoot the window end by one
	// frame's delta at the fulfiller's decode).
	void UpdatePoseAttributeRequestRanges();

	FUAFAlignSequencePostAnimOp PostAnimOp;
	const FUAFAlignSequenceAnimNodeDesc* Data = nullptr;

	// Persistent request registration (module component reached via the node component cache).
	FUAFPoseAttributeRequestOwner RequestOwner;
	int64 BoneRequestHandle = INDEX_NONE;
	int64 RootMotionRequestHandle = INDEX_NONE;

	// Window state the request reconcile consumes - written in PreUpdate (notify path) or
	// PostUpdate (graph path, consumed next PreUpdate). The bone request is only posted when a
	// label is authored (notify path); the legacy marker path has no label and warps via the
	// remaining root motion alone.
	FUAFBoneTransformLabelBinding RequestBoneLabel;
	float RequestSecondsToWindowEnd = 0.f;
	bool bRequestWindowValid = false;
	bool bRequestBoneValid = false;
};

// Immediate notify that spawns FUAFAlignSequenceAnimNode for its span; successor
// to the marker state above, kept for existing assets.
UCLASS(Experimental, MinimalAPI, Blueprintable, Const, hidecategories=Object, collapsecategories, meta = (DisplayName = "UAF Align Sequence"))
class UUAFAlignSequenceNotifyState : public UUAFSpawnModifierNotifyState
{
	GENERATED_BODY()

public:
	UUAFAlignSequenceNotifyState(const FObjectInitializer& ObjectInitializer);

	// UUAFSpawnModifierNotifyState impl. Bakes this notify's params and the span's timings into the
	// spawned desc - the payload is only valid during this call.
	virtual TInstancedStruct<FUAFAnimNodeDesc> MakeModifierNodeDesc(const FUAFNotifyPayload& InPayload) const override;

	// Abstract-skeleton label of the bone to land on the align transform. Unset = align the root.
	UPROPERTY(EditAnywhere, Category = TargetTransform)
	FUAFBoneTransformLabelBinding AlignBoneLabel;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform RootBoneTransform;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform AlignBoneTransform;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform AlignBoneTransformOffset;
};

} // namespace UE::UAF
