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
			checkf(UpdateContext != nullptr, TEXT("Attempting to destroy an anim node without a live update context is not allowed"));

			UpdateContext->GetGCReferences().UnregisterWithGC(this);
		}
	}

	int32 FUAFAnimNode::AddChild(FUAFAnimNodePtr&& Child)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry"));
		return Children.Add(MoveTemp(Child));
	}

	int32 FUAFAnimNode::AddChild(const FUAFAnimNodePtr& Child)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry"));
		return Children.Add(Child);
	}

	bool FUAFAnimNode::RemoveChild(const FUAFAnimNodePtr& Child)
	{
		if (!Child)
		{
			// Cannot remove unknown child
			return false;
		}

		const int32 ChildIndex = Children.IndexOfByKey(Child);
		if (ChildIndex != INDEX_NONE)
		{
			Children.RemoveAt(ChildIndex, EAllowShrinking::No);
			return true;
		}

		// Attempting to remove an unknown child
		return false;
	}

	void FUAFAnimNode::RemoveChildAt(int32 ChildIndex)
	{
		Children.RemoveAt(ChildIndex, EAllowShrinking::No);
	}

	void FUAFAnimNode::SetChildAt(const FUAFAnimNodePtr& Child, int32 ChildIndex)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry"));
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
}
