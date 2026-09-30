// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFBlendStackNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"
#include "UAF/AnimNodeCore/UAFNetArchive.h"
#include "UAF/AnimNodes/UAFSimpleTransitionNode.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF
{
FUAFBlendStackNode::FUAFBlendStackNode(FUAFAnimGraphUpdateContext& Context)
	: FUAFAnimNode(Context)
{
	InitializeAs<FUAFBlendStackNode>(Context);

	// Reserve a child entry
	AddChild(nullptr);
}

void FUAFBlendStackNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	SCOPED_NAMED_EVENT(AnimNode_BlendStack_PreUpdate, FColor::Red);

	PruneTransitions();

	ValidateSingleChild();
}

void FUAFBlendStackNode::PruneTransitions()
{
	if (bTransitionCompleted)
	{
		if (const FUAFAnimNodePtr& Child = GetChild())
		{
			if (IUAFTransitionNode* TransitionInstance = Cast<IUAFTransitionNode>(Child))
			{
				if (TransitionInstance->IsComplete())
				{
					// Our transition is complete, prune it
					FUAFAnimNodePtr Target = TransitionInstance->Prune();
					SetChildAt(0, Target);
				}
			}
		}

		bTransitionCompleted = false;
	}
}
	
void FUAFBlendStackNode::TransitionTo(FUAFAnimGraphUpdateContext& Context, FUAFAnimNode* TargetChild, const FUAFTransitionDesc* Transition)
{
	if (ensure(TargetChild))
	{
		if (const FUAFAnimNodePtr SourceChild = ReleaseChild())
		{
			FUAFAnimNodePtr TransitionChild;
			if (Transition)
			{
				TransitionChild = Transition->CreateInstance(Context, SourceChild, TargetChild);
			}
			else
			{
				TransitionChild = MakeAnimNode<FUAFSimpleTransitionNode>(Context, SourceChild, TargetChild, 0.1f, EAlphaBlendOption::Linear);
			}

			SetChild(TransitionChild);
		}
		else
		{
			SetChild(TargetChild);
		}
	}
}

#if UAF_TRACE_ENABLED
	
FString FUAFBlendStackNode::GetDebugName() const
{
	static FString BlendStackName("Blend Stack");
	return BlendStackName;
}

UStruct* FUAFBlendStackNode::GetDebugStruct() const
{
	return FUAFAnimNodeDesc::StaticStruct();
}

#endif

void FUAFBlendStackNode::ValidateSingleChild()
{
	if (GetChild())
	{
		// We have a valid child, we'll simply pass-through
		SetPostAnimOp(nullptr);
	}
	else if (!GetPostAnimOp())
	{
		// We have no valid child, we'll output an empty AnimOp
		SetPostAnimOp(FUAFNullAnimOp::Get());
	}
}

void* FUAFBlendStackNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
{
	if (Id == IUAFTransitionContainerNode::InterfaceId)
	{
		return static_cast<IUAFTransitionContainerNode*>(this);
	}

	return FUAFAnimNode::GetInterface(Id, VisitorStack);
}

void FUAFBlendStackNode::NotifyTransitionComplete(const IUAFTransitionNode& TransitionNode)
{
	bTransitionCompleted = true;
}

void FUAFBlendStackNode::NetSerialize(FUAFNetArchive& NetAr)
{
	FUAFAnimNode::NetSerialize(NetAr);

	FUAFMemoryArchive& Ar = NetAr;

	// Consumed by the next update to prune the stack; dropping it keeps a finished source alive an update longer
	Ar << bTransitionCompleted;
}

void FUAFBlendStackNode::PostNetSerialize(FUAFAnimGraphUpdateContext& Context)
{
	FUAFAnimNode::PostNetSerialize(Context);

	// The EForceInit constructor skips this, and clusters only run a node's PreUpdate, which prunes the
	// stack and picks its output AnimOp, when InitializeAs has recorded that it has one
	InitializeAs<FUAFBlendStackNode>(Context);
}

}
