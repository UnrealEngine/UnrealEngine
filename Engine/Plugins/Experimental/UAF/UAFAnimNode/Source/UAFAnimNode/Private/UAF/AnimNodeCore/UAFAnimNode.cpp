// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNode.h"

namespace UE::UAF
{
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
}
