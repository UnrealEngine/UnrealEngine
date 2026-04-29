// Copyright Epic Games, Inc. All Rights Reserved.
#include "UAF/AnimNodes/UAFTwoWayBlendNode.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFTwoWayBlendNode)

namespace UE::UAF
{
	FUAFTwoWayBlendNode::FUAFTwoWayBlendNode(FUAFAnimGraphUpdateContext& Context, const FUAFTwoWayBlendDesc& InDesc)
		: FUAFAnimNode(Context), Desc(InDesc)
	{
		InitializeAs<FUAFTwoWayBlendNode>(Context);
		
		BlendAnimOp.SetDebugOwner(this);

		// always have two chilren (sometimes one or the other may be null if it is inactive)
		AddChild(nullptr);
		AddChild(nullptr);
	}

	FUAFAnimNodePtr FUAFTwoWayBlendNode::CreateChild(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeData* ChildData) const
	{
		if (ChildData)
		{
			return ChildData->CreateInstance(Context);
		}
		
		return MakeAnimNode<FUAFNullPoseNode>(Context);
	}

	void FUAFTwoWayBlendNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		AlphaValue = Desc.Alpha.GetValue(Context.GetVariablesOwner());
		UAF_TRACE_ANIMNODE_VALUE(Context, this, "Alpha", AlphaValue);

		bool FirstChildActive = AlphaValue < 1;
		bool SecondChildActive = AlphaValue > 0;

		// create/destroy children based on AlphaValue (we could also have a mode where we pre-allocate children and never destroy them)
		// Alpha <= 0 : only first child is non-null
		// Alpha >= 1 : only second child is non-null
		
		if (FirstChildActive)
		{
			if (!GetChildAt(ChildAIndex))
			{
				SetChildAt(ChildAIndex,CreateChild(Context, Desc.A.Get().GetPtr()));
			}
		}
		else
		{
			if (GetChildAt(ChildAIndex))
			{
				SetChildAt(ChildAIndex, nullptr);
			}		
		}
		
		if (SecondChildActive)
		{
			if (!GetChildAt(ChildBIndex))
			{
				SetChildAt(ChildBIndex,CreateChild(Context, Desc.B.Get().GetPtr()));
			}
		}
		else
		{
			if (GetChildAt(ChildBIndex))
			{
				SetChildAt(ChildBIndex, nullptr);
			}		
		}

		if (FirstChildActive && SecondChildActive)
		{
			// Both children active, setup post anim op
			BlendAnimOp.SetInterpolationAlpha(AlphaValue);
			if (!GetPostAnimOp())
			{
				SetPostAnimOp(&BlendAnimOp);
			}
		}
		else if (FirstChildActive || SecondChildActive)
		{
			if (GetPostAnimOp())
			{
				SetPostAnimOp(nullptr);
			}
		}
	}
	
	void* FUAFTwoWayBlendNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		const FUAFAnimNodePtr& ChildA = GetChildAt(ChildAIndex);
		const FUAFAnimNodePtr& ChildB = GetChildAt(ChildBIndex);
		
		// push children in reverse priority order (null children are handled during traversal, so simpler to just not check here)
		if (AlphaValue < 0.5f)
		{
			VisitorStack.Add(ChildB);
			VisitorStack.Add(ChildA);
		}
		else
		{
			VisitorStack.Add(ChildA);
			VisitorStack.Add(ChildB);
		}
		
		return nullptr;
	}

#if UAF_TRACE_ENABLED

	FString FUAFTwoWayBlendNode::GetDebugName() const
	{
		static FString TwoWayBlendName("Two Way Blend");
		return TwoWayBlendName;
	}

	UStruct* FUAFTwoWayBlendNode::GetDebugStruct() const
	{
		return FUAFTwoWayBlendDesc::StaticStruct();
	}

#endif

	FUAFAnimNodePtr FUAFTwoWayBlendDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFTwoWayBlendNode>(Context, *this);
	}
}
