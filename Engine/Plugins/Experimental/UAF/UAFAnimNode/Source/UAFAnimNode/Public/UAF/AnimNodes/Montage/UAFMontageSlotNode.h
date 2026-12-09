// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UAFAnimNodeMontageTypes.h"
#include "UAF/AnimNodeCore/IUAFTransitionContainerNode.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"
#include "UAF/AnimOps/UAFAppendNotifiesAnimOp.h"
#include "UAF/AnimOps/UAFExtrapolateTowardsPoseAnimOp.h"
#include "UAF/AnimOps/UAFRollingPoseBufferAnimOp.h"

#include "UAFMontageSlotNode.generated.h"

#define UE_API UAFANIMNODE_API

enum class EAlphaBlendOption : uint8;

namespace UE::UAF
{
	class FUAFMontageInertialTransitionNode;

	/** How a montage slot blends when a montage inertializes in or out of it. */
	UENUM()
	enum class EUAFMontageSlotInertializationMode : uint8
	{
		// Plays the rebuilt montage tree with the offset from the recorded slot output added, decaying that offset to zero.
		Inertialize,

		// Extrapolates the recorded slot output and cross-fades it into the rebuilt montage tree.
		// Cheaper than inertializing, but long blends can break joint limits.
		DeadBlend,
	};

	USTRUCT(DisplayName = "Montage Slot")
	struct FUAFMontageSlotNodeDesc : public FUAFAnimNodeDesc
	{
		GENERATED_BODY()

		// Node providing the input pose montages blend against
		UPROPERTY(EditAnywhere, Category = Properties)
		FUAFAnimNodeDescEx Input;

		// The name of this slot
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FName SlotName;

		/**
		 * Whether montages in this slot are allowed to inertialize.
		 * Without it inertializing montages snap in and out.
		 * Inertializing requires copying this slot's output pose every update, so only enable this for slots that play inertializing montages.
		 */
		UPROPERTY(EditAnywhere, Category = Properties)
		bool bSupportInertialization = false;

		/**
		 * How the slot blends when a montage inertializes in or out of it.
		 * Only used while bSupportInertialization is set.
		 * Dead blending takes its blend curve from the montage's blend settings.
		 * Custom blend curves and blend profiles are not supported.
		 */
		UPROPERTY(EditAnywhere, Category = Properties, meta = (EditCondition = "bSupportInertialization", EditConditionHides))
		EUAFMontageSlotInertializationMode InertializationMode = EUAFMontageSlotInertializationMode::Inertialize;

		/** How the recorded slot output is extrapolated while it is cross-faded out. */
		UPROPERTY(EditAnywhere, Category = Properties, meta = (EditCondition = "bSupportInertialization && InertializationMode == EUAFMontageSlotInertializationMode::DeadBlend", EditConditionHides))
		FUAFExtrapolateTowardsSettings DeadBlendSettings;

		// FUAFAnimNodeDesc impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};
	
	// Montage Slot Anim Node
	//
	// In-Slot Blending:
	// This node makes use of the transition system to handle multiple montages playing within the same slot and blending them correctly.
	//
	// Inertialization:
	// If opted into inertialization, it is handled at the slot level rather than per montage.
	// The slot records a two-frame history of its own blended output. When a montage inertializes in or out, the slot rebuilds its tree from the
	// tracked montage data and wraps the result in one inertialization transition that blends away from the recorded pose.
	// That keeps the pose being blended away from out of the tree entirely, which is what lets everything still playing stay live inside the transition's target.
	class FUAFMontageSlotNode : public FUAFAnimNode, public IUAFTransitionContainerNode
	{
	public:
		UE_API explicit FUAFMontageSlotNode(FUAFAnimGraphUpdateContext& Context, const FUAFMontageSlotNodeDesc& InData);
		
		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

		// IUAFTransitionContainerNode impl
		UE_API virtual void NotifyTransitionComplete(const IUAFTransitionNode& TransitionNode) override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		// Creates an anim node based on the Input node in the Desc
		FUAFAnimNodePtr CreateInputNode(FUAFAnimGraphUpdateContext& Context) const;
		
		// Updates the tracked montage data with updated information from the montage component
		void UpdateMontageData(const FUAFAnimGraphUpdateContext& Context);
		
		// Prunes any finished transitions within the tree if bTransitionCompleted is set
		void PruneTransitions();

		// Updates the anim node tree that represents all playing montages in this slot and their blend behavior
		// Adds new montage player nodes if relevant and inserts them and their transition in the right place in the tree
		void UpdateNodeTree(FUAFAnimGraphUpdateContext& Context);

		// The inertialization a montage requested for this slot, copied out of the montage component's request.
		struct FSlotInertialization
		{
			float Duration = 0.0f;

			// Only dead blending uses it.
			// Inertializing always decays its offset the same way.
			EAlphaBlendOption BlendOption{};
		};

		// Returns the inertialization requested for this slot this update.
		// Returns an unset value when no montage in this slot inertializes, or when the request has no duration.
		TOptional<FSlotInertialization> FindInertialization(const FUAFAnimGraphUpdateContext& Context) const;

		// Returns this node's child when it is an inertialization transition that hasn't completed, otherwise nullptr.
		const FUAFMontageInertialTransitionNode* FindRunningInertialTransition() const;

		// Returns the duration in seconds for an inertialization that is about to replace this node's child.
		// When it interrupts a running inertialization, it records the time that one had left as InertializationDeficit.
		// From the second interruption in a row, it shortens the duration by that time, down to zero, which snaps.
		// When it interrupts nothing, it clears InertializationDeficit and returns RequestedDuration.
		// Dead blending always gets RequestedDuration.
		// Call it before the child is replaced, while the interrupted inertialization is still in place.
		float ApplyInertializationDeficit(float RequestedDuration);

		// Pays down InertializationDeficit by DeltaTime in seconds while an inertialization runs, and clears it once none does.
		void UpdateInertializationDeficit(float DeltaTime);

		// Replaces this node's child with an inertialization transition that blends from the recorded slot output to the child.
		void CreateInertializationTransition(FUAFAnimGraphUpdateContext& Context, const FSlotInertialization& Inertialization);

		// Returns the root of the montage tree.
		// While an inertialization transition is in flight this is its target, not this node's child.
		FUAFAnimNodePtr GetMontageTreeRoot() const;

		// Replaces the root of the montage tree, see GetMontageTreeRoot.
		void SetMontageTreeRoot(const FUAFAnimNodePtr& NewRoot);

		// Detaches the input pose node from the bottom of the montage tree so it can be reused, or returns nullptr if a montage covered it and it was dropped.
		FUAFAnimNodePtr DetachInputNode(FUAFAnimGraphUpdateContext& Context);

	private:
		static constexpr int32 SourceChildIndex = 0;
		
		// Set by NotifyTransitionComplete to flag if we have to prune transitions on the next PreUpdate
		bool bTransitionCompleted = false;
		
		// If we had any active montage entries during the last update
		bool bHadActiveEntriesLastFrame = false;

		// Set by UpdateMontageData when a montage started, stopped or started blending out in this slot this update.
		// Together with an inertialization request for the slot group this is what triggers an inertialization.
		bool bMontagesChangedThisUpdate = false;

		// Inertialization time in seconds lost to interruptions, paid down while an inertialization runs.
		// From the second interruption in a row, each new inertialization is shortened by it, as FAnimNode_Inertialization does.
		// Without that, montages that keep interrupting each other blend towards a target that never settles, and the pose contorts.
		float InertializationDeficit = 0.0f;

		// Total weight of all non-additive montages
		float TotalNonAdditiveMontageWeight = 0.0f;

		// Slot group of Data.SlotName, read from the montages played in this slot.
		// Inertialization requests are stored by slot group.
		// Kept after the last montage leaves, so a stop can still find its request.
		FName SlotGroupName = NAME_None;
		
		// Desc data for this node
		const FUAFMontageSlotNodeDesc& Data;
		
		// Contains this slot's active montage entries and is pushed onto the update context so the montage nodes and blends below us can read them
		FUAFMontageSlotData MontageSlotData;

		// Notify-only op that dispatches this slot's pre-filtered montage notifies, gathered from the montage component each update.
		FUAFAppendNotifiesAnimOp SlotNotifyDispatchOp;

		// This slot's own output from the two previous evaluations, recorded by RecordSlotOutputOp.
		// Two are enough to blend away from the last output with its velocity.
		FUAFRollingPoseBuffer SlotPoseBuffer{ /*InCapacity*/ 2 };

		// Records the slot's output into SlotPoseBuffer
		FUAFRollingPoseBufferAnimOp RecordSlotOutputOp;

		// The post ops run on the slot output: the notify dispatch, followed by the recorder when inertialization is supported
		FUAFAnimOp* SlotOutputOpsArray[2] = {};
		FUAFAnimOpArrayView SlotOutputOps;
	};
}

#undef UE_API
