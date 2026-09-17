// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAFAnimNodeMontageTypes.h"
#include "UAF/AnimNodeCore/IUAFTransitionContainerNode.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimOps/UAFAppendNotifiesAnimOp.h"

#include "UAFMontageSlotNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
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
		
		// FUAFAnimNodeDesc impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};
	
	// Montage slot anim node.
	// Makes use of the transition system to handle multiple montages playing within the same slot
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
	
	private:
		static constexpr int32 SourceChildIndex = 0;
		
		// Set by NotifyTransitionComplete to flag if we have to prune transitions on the next PreUpdate
		bool bTransitionCompleted = false;
		
		// If we had any active montage entries during the last update
		bool bHadActiveEntriesLastFrame = false;
		
		// Total weight of all non-additive montages
		float TotalNonAdditiveMontageWeight = 0.0f;
		
		// Desc data for this node
		const FUAFMontageSlotNodeDesc& Data;
		
		// Contains this slot's active montage entries and is pushed onto the update context so the montage nodes and blends below us can read them
		FUAFMontageSlotData MontageSlotData;

		// Notify-only op that dispatches this slot's pre-filtered montage notifies, gathered from the montage component each update. 
		FUAFAppendNotifiesAnimOp SlotNotifyDispatchOp;
	};
}

#undef UE_API
