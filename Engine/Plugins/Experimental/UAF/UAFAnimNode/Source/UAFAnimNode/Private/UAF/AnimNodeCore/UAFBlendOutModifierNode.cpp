// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFBlendOutModifierNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

namespace UE::UAF
{
	FUAFBlendOutModifierNode::FUAFBlendOutModifierNode(FUAFAnimGraphUpdateContext& Context)
		: FUAFModifierAnimNode(Context)
	{
		InitializeAs<FUAFBlendOutModifierNode>(Context);
	}

	void FUAFBlendOutModifierNode::SetWrappedNode(const FUAFAnimNodePtr& Node)
	{
		if (!Node)
		{
			// Our owner takes us out of the traversal when we wrap nothing, so we need no pose to stand in for
			// the missing one. An empty slot also keeps GetChild() honest about whether we hold a pose.
			ClearChild();
			return;
		}

		FUAFAnimGraphUpdateContext* UpdateContext = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
		checkf(UpdateContext != nullptr, TEXT("Setting the wrapped pose requires a live update context."));

		SetChild(*UpdateContext, Node);
	}

	void FUAFBlendOutModifierNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		// Pushing when we aren't blending out would be a no-op, the flag is sticky
		bPushedIsBlendingOut = bIsBlendingOut;

		if (bPushedIsBlendingOut)
		{
			Context.PushIsBlendingOut(true);
		}
	}

	void FUAFBlendOutModifierNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		if (bPushedIsBlendingOut)
		{
			Context.PopIsBlendingOut();
			bPushedIsBlendingOut = false;
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFBlendOutModifierNode::GetDebugName() const
	{
		static FString Name(TEXT("Blend Out Modifier"));
		return Name;
	}
#endif
}
