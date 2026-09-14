// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/Montage/UAFMontageTransitionNode.h"

#include "Animation/AnimTypes.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"
#include "UAF/AnimNodeCore/IUAFTransitionContainerNode.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "UAF/AnimNodes/Montage/UAFMontageSlotNode.h"

namespace UE::UAF
{
	FUAFMontageTransitionNodeBase::FUAFMontageTransitionNodeBase(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr InSource, FUAFAnimNodePtr InTarget, const int32 InMontageInstanceID)
		: FUAFTimedTransitionNode(Context, InSource, InTarget, /*InDuration*/ 1.0f, EAlphaBlendOption::Custom, EUAFTimedTransitionPhaseSync::None)
		, MontageInstanceID(InMontageInstanceID)
	{
		checkf(InSource && InTarget, TEXT("A montage transition always wraps an existing source and a montage pose target."));
	}

	bool FUAFMontageTransitionNodeBase::IsComplete() const
	{
		return TransitionState != EUAFMontageTransitionState::BlendActive;
	}

	FUAFAnimNodePtr FUAFMontageTransitionNodeBase::PruneTarget()
	{
		ensure(IsComplete());

		FUAFAnimNodePtr Target = ReleaseTarget();

		while(Target)
		{
			if (IUAFTransitionNode* TransitionInstance = Cast<IUAFTransitionNode>(Target))
			{
				if (TransitionInstance->IsComplete())
				{
					if (const IUAFMontageTransitionNode* MontageTransition = Cast<IUAFMontageTransitionNode>(Target))
					{
						Target = (MontageTransition->GetMontageTransitionState() == EUAFMontageTransitionState::BlendCompleteToSource)
						? TransitionInstance->ReleaseSource()
						: TransitionInstance->ReleaseTarget();
						
						continue;
					}
				}
			}
			break;
		}

		return Target;
	}

	FUAFAnimNodePtr FUAFMontageTransitionNodeBase::PruneSource()
	{
		ensure(IsComplete());

		FUAFAnimNodePtr Source = ReleaseSource();

		while(Source)
		{
			if (IUAFTransitionNode* TransitionInstance = Cast<IUAFTransitionNode>(Source))
			{
				if (TransitionInstance->IsComplete())
				{
					if (const IUAFMontageTransitionNode* MontageTransition = Cast<IUAFMontageTransitionNode>(Source))
					{
						Source = (MontageTransition->GetMontageTransitionState() == EUAFMontageTransitionState::BlendCompleteToSource)
						? TransitionInstance->ReleaseSource()
						: TransitionInstance->ReleaseTarget();
						
						continue;
					}
				}
			}
			break;
		}

		return Source;
	}

	bool FUAFMontageTransitionNodeBase::IsAdditive() const
	{
		return false;
	}

	FUAFAnimNodePtr FUAFMontageTransitionNodeBase::SetSourceNode(FUAFAnimNodePtr NewSource)
	{
		FUAFAnimNodePtr Source = GetChildAt(SourceChildIndex);
		SetChildAt(SourceChildIndex, MoveTemp(NewSource));
		return Source;
	}

	void FUAFMontageTransitionNodeBase::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_UAFMontageTransitionNode, FColor::Blue);

		// Check if any nested transitions are complete
		if (FUAFAnimNode* SourceChild = GetChildAt(SourceChildIndex))
		{
			const IUAFTransitionNode* NestedTransition = Cast<IUAFTransitionNode>(SourceChild);
			if (NestedTransition && NestedTransition->IsComplete())
			{
				if (IUAFMontageTransitionNode* NestedMontageTransition = Cast<IUAFMontageTransitionNode>(SourceChild))
				{
					const FUAFAnimNodePtr NewSource = (NestedMontageTransition->GetMontageTransitionState() == EUAFMontageTransitionState::BlendCompleteToSource)
						? NestedMontageTransition->PruneSource()
						: NestedMontageTransition->PruneTarget();

					SetChildAt(SourceChildIndex, NewSource);
				}
			}
		}

		const FMontageBlendData* BlendDataPtr = nullptr;

		// Skip modifiers. A modifier reports its child for every interface query, so an upward search
		// that starts on one walks straight back down into us and never terminates.
		if (FUAFAnimNode* ParentNode = GetParent(EUAFAnimNodeSearchMode::StopAtNonModifier))
		{
			if (IUAFMontageSlotContainerNode* ParentContainer = ParentNode->FindInterface<IUAFMontageSlotContainerNode>())
			{
				BlendDataPtr = ParentContainer->GetMontageBlendData(MontageInstanceID);
			}
		}

		if (BlendDataPtr)
		{
			const FMontageBlendData& BlendData = *BlendDataPtr;
			MontageWeight = BlendData.NormalizedMontageWeight;
			bIsMontageBlendingOut = BlendData.bIsBlendingOut;
			UpdateBlendOp(BlendData);
			// If actively blending, check if we are now done
			if (TransitionState == EUAFMontageTransitionState::BlendActive)
			{
				if (CanCompleteTransitionToTarget(BlendData))
				{
					// Montage covers everything below: keep the montage (target), drop the source.
					CompleteToTarget();
				}
				else if (CanCompleteTransitionToSource(BlendData))
				{
					// Montage faded away: keep the source, drop the montage (target).
					CompleteToSource();
				}
			}
		}
		else
		{
			ResetBlendOp();
			CompleteToSource();
			MontageWeight = 0.0f;
			bIsMontageBlendingOut = false;
		}
		
		UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "NormalizedMontageWeight", MontageWeight);
		UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "IsBlendingOut", bIsMontageBlendingOut);
	}
	
	void FUAFMontageTransitionNodeBase::CompleteToTarget()
	{
		TransitionState = EUAFMontageTransitionState::BlendCompleteToTarget;
		NotifyParentComplete();
	}
	
	void FUAFMontageTransitionNodeBase::CompleteToSource()
	{
		TransitionState = EUAFMontageTransitionState::BlendCompleteToSource;
		NotifyParentComplete();
	}

	bool FUAFMontageTransitionNodeBase::CanCompleteTransitionToTarget(const FMontageBlendData& BlendData) const
	{
		return BlendData.NormalizedMontageWeight >= 1.0f - ZERO_ANIMWEIGHT_THRESH && !BlendData.bIsBlendingOut;
	}

	bool FUAFMontageTransitionNodeBase::CanCompleteTransitionToSource(const FMontageBlendData& BlendData) const
	{
		return BlendData.NormalizedMontageWeight <= ZERO_ANIMWEIGHT_THRESH && BlendData.bIsBlendingOut;
	}

	void FUAFMontageTransitionNodeBase::NotifyParentComplete() const
	{
		// Skip modifiers, otherwise the search walks back down into us and we notify ourself
		if (FUAFAnimNode* ParentNode = GetParent(EUAFAnimNodeSearchMode::StopAtNonModifier))
		{
			if (IUAFTransitionContainerNode* ParentContainer = ParentNode->FindInterface<IUAFTransitionContainerNode>())
			{
				ParentContainer->NotifyTransitionComplete(*this);
			}
		}
	}

	void* FUAFMontageTransitionNodeBase::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == IUAFMontageTransitionNode::InterfaceId)
		{
			return static_cast<IUAFMontageTransitionNode*>(this);
		}

		if (Id == IUAFMontageDataNode::InterfaceId)
		{
			return static_cast<IUAFMontageDataNode*>(this);
		}
		
		if (Id == IUAFMontageSlotContainerNode::InterfaceId)
		{
			// Adding the parent to allow the interface call to progress up the hierarchy.
			// Skip modifiers: a modifier reports its child, which would send the search back down into us.
			VisitorStack.Add(GetParent(EUAFAnimNodeSearchMode::StopAtNonModifier));
			return nullptr;
		}

		return FUAFTimedTransitionNode::GetInterface(Id, VisitorStack);
	}

	float FUAFMontageTransitionNodeBase::GetChildBlendWeight(int32 ChildIndex) const
	{
		if (ChildIndex == SourceChildIndex)
		{
			return 1.0f - MontageWeight;
		}
		
		return MontageWeight;
	}

	bool FUAFMontageTransitionNodeBase::GetChildIsBlendingOut(int32 ChildIndex) const
	{
		if (TransitionState == EUAFMontageTransitionState::BlendActive)
		{
			if (ChildIndex == SourceChildIndex)
			{
				// if the montage is blending out, the source can't be blending out. 
				return !bIsMontageBlendingOut;
			}
			
			return bIsMontageBlendingOut;
		}
		
		return false;
	}

	EUAFMontageTransitionState FUAFMontageTransitionNodeBase::GetMontageTransitionState() const
	{
		return TransitionState;
	}

	int32 FUAFMontageTransitionNodeBase::GetMontageInstanceID() const
	{
		return MontageInstanceID;
	}

#if UAF_TRACE_ENABLED
	FString FUAFMontageTransitionNodeBase::GetDebugName() const
	{
		return FString::Printf(TEXT("Montage Transition")); 
	}

	UStruct* FUAFMontageTransitionNodeBase::GetDebugStruct() const
	{
		return FUAFTransitionDesc::StaticStruct();
	}

#endif
}
