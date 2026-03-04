// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNode.h"

namespace UE::UAF
{
	FUAFAnimNode::~FUAFAnimNode()
	{
#if DO_CHECK
		checkf(bIsInitialized, TEXT("Attempting to destroy an anim node that was not initialized. Did you forget to call InitializeAs?"));
#endif

		if (bHasAddReferencedObjects)
		{
			FUAFAnimGraphUpdateContext* UpdateContext = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
			checkf(UpdateContext != nullptr, TEXT("Attempting to destroy an anim node without a live update context is not allowed."));

			UpdateContext->GetGCReferences().UnregisterWithGC(this);
		}
	}

	void FUAFAnimNode::Reset()
	{
		checkf(Parent == nullptr, TEXT("Attempting to reset a node that has a parent."));

		// Detach our children and reset everything
		for (const FUAFAnimNodePtr& Child : Children)
		{
			if (Child)
			{
				Child->Parent = nullptr;
			}
		}
		Children.Reset();

		PreAnimOp = nullptr;
		PostAnimOp = nullptr;
		TotalWeight = 0.0f;
		bIsBlendingOut = false;
		bIsNewlyRelevant = true;
	}

	int32 FUAFAnimNode::AddChild(FUAFAnimNodePtr&& Child)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry."));

		if (Child)
		{
			checkf(Child->Parent == nullptr, TEXT("Attempting to add a child that already has a parent."));
			Child->Parent = this;
		}

		return Children.Add(MoveTemp(Child));
	}

	int32 FUAFAnimNode::AddChild(const FUAFAnimNodePtr& Child)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry."));

		if (Child)
		{
			checkf(Child->Parent == nullptr, TEXT("Attempting to add a child that already has a parent."));
			Child->Parent = this;
		}

		return Children.Add(Child);
	}

	bool FUAFAnimNode::RemoveChild(const FUAFAnimNodePtr& Child)
	{
		if (!Child)
		{
			// Cannot remove unknown child
			return false;
		}

		if (Child->Parent != this)
		{
			// Attempting to remove an unknown child
			return false;
		}

		const int32 ChildIndex = Children.IndexOfByKey(Child);
		check(ChildIndex != INDEX_NONE);

		Child->Parent = nullptr;
		Children.RemoveAt(ChildIndex, EAllowShrinking::No);
		return true;
	}

	void FUAFAnimNode::RemoveChildAt(int32 ChildIndex)
	{
		if (FUAFAnimNodePtr& Child = Children[ChildIndex])
		{
			Child->Parent = nullptr;
		}

		Children.RemoveAt(ChildIndex, EAllowShrinking::No);
	}

	void FUAFAnimNode::SetChildAt(const FUAFAnimNodePtr& Child, int32 ChildIndex)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry."));

		if (FUAFAnimNodePtr& PrevChild = Children[ChildIndex])
		{
			PrevChild->Parent = nullptr;
		}

		if (Child)
		{
			checkf(Child->Parent == nullptr, TEXT("Attempting to add a child that already has a parent."));
			Child->Parent = this;
		}

		Children[ChildIndex] = Child;
	}

	void FUAFAnimNode::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		// Don't inline to ensure that we have a unique branch target for derived types that don't override this
	}

	void FUAFAnimNode::PostUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		// Don't inline to ensure that we have a unique branch target for derived types that don't override this
	}

	void FUAFAnimNode::QueueForDestruction()
	{
		FUAFAnimGraphUpdateContext* UpdateContext = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
		checkf(UpdateContext != nullptr, TEXT("Attempting to destroy an anim node without a live update context is not allowed."));

		// We queue ourself for destruction to avoid recursive tear down
		UpdateContext->QueueForDestruction(this);
	}
}
