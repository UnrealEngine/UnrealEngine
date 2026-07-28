// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/Montage/UAFMontagePlayerNode.h"

#include "Animation/AnimMontage.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"
#include "Injection/UAFMontageComponent.h"
#include "UAF/AnimNodes/Montage/UAFMontageSlotNode.h"

namespace UE::UAF
{
	FUAFMontagePlayerNode::FUAFMontagePlayerNode(FUAFAnimGraphUpdateContext& Context, const int32 InMontageInstanceID, const FName& InMontageName)
		: FUAFAnimNode(Context)
		, MontageInstanceID(InMontageInstanceID)
		, MontageName(InMontageName)
	{
		InitializeAs<FUAFMontagePlayerNode>(Context);
		DecompressAnimOp.SetDebugOwner(this);
		// Montage notifies are dispatched on a per-slot basis by the slot node
		DecompressAnimOp.SetExtractNotifies(false);

		SetPostAnimOp(FUAFNullAnimOp::Get());
	}

	void FUAFMontagePlayerNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		SCOPED_NAMED_EVENT(AnimNode_PreUpdate_UAFMontagePlayerNode, FColor::Blue);
		
		bool bValidAnimSetup = false;
		if (!CachedMontageSlotContainer)
		{
			// The slot container should never change during the lifetime of this node, so try and cache it
			CachedMontageSlotContainer = GetParent() ? GetParent()->FindInterface<IUAFMontageSlotContainerNode>() : nullptr;
		}
		
		if (CachedMontageSlotContainer)
		{
			if (const FMontagePoseData* PoseData = CachedMontageSlotContainer->GetMontagePoseData(MontageInstanceID))
			{
				if (PoseData->WeakAnimationSequence.IsValid())
				{
					bValidAnimSetup = true;
					if (DecompressAnimOp.GetAnimSequence() != PoseData->WeakAnimationSequence.Get())
					{
						// A new animation is playing in this montage instance, so re-init the decompress anim op
						constexpr bool bInterpolate = true;
						constexpr bool bExtractTrajectory = true;
						DecompressAnimOp.Initialize(PoseData->WeakAnimationSequence.Get(), PoseData->AnimPosition, PoseData->bIsLooping, bInterpolate, bExtractTrajectory);
					}
					
					DecompressAnimOp.SetSampleState(PoseData->AnimPosition, PoseData->DeltaTimeRecord);
					SetPostAnimOp(&DecompressAnimOp);
					
					UAF_TRACE_ANIMNODE_VALUE(Context, this, "Animation", PoseData->WeakAnimationSequence.Get());
					UAF_TRACE_ANIMNODE_VALUE(Context, this, "Position",  PoseData->AnimPosition);
					UAF_TRACE_ANIMNODE_VALUE(Context, this, "Delta",  PoseData->DeltaTimeRecord.Delta);
					UAF_TRACE_ANIMNODE_VALUE(Context, this, "IsLooping",  PoseData->bIsLooping);
				}
			}
		}
		
		if (!bValidAnimSetup)
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}
	
	void* FUAFMontagePlayerNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == IUAFMontageDataNode::InterfaceId)
		{
			return static_cast<IUAFMontageDataNode*>(this);
		}

		return FUAFAnimNode::GetInterface(Id, VisitorStack);
	}

	void FUAFMontagePlayerNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFMontagePlayerNode* That = static_cast<FUAFMontagePlayerNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFDecompressAnimSequenceAnimOp::StaticStruct(), &That->DecompressAnimOp);
	}
	
	int32 FUAFMontagePlayerNode::GetMontageInstanceID() const
	{
		return MontageInstanceID;
	}

#if UAF_TRACE_ENABLED
	FString FUAFMontagePlayerNode::GetDebugName() const
	{
		return MontageName.ToString();
	}

	UStruct* FUAFMontagePlayerNode::GetDebugStruct() const
	{
		return FUAFAnimNodeDesc::StaticStruct();
	}
#endif
}
