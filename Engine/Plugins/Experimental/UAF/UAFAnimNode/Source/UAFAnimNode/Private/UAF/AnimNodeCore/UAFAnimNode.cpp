// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "ObjectTrace.h"

namespace UE::UAF
{
	FUAFAnimNode::~FUAFAnimNode()
	{
#if DO_CHECK
		checkf(bIsInitialized, TEXT("Attempting to destroy an anim node that was not initialized. Did you forget to call InitializeAs?"));
#endif

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
		if (ClusterHandle.IsOwner())
		{
			FUAFAnimNodeCluster::ReleaseCluster(*this);
		}
#endif

		if (bHasAddReferencedObjects)
		{
			FUAFAnimGraphUpdateContext* UpdateContext = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
			checkf(UpdateContext != nullptr, TEXT("Attempting to destroy an anim node without a live update context is not allowed."));

			UpdateContext->GetGCReferences().UnregisterWithGC(this);
		}

#if UAF_TRACE_ENABLED
		if (FUAFAnimGraphUpdateContext* UpdateContext = FUAFAnimGraphUpdateContext::GetCurrentFromTLS())
		{
			TRACE_INSTANCE_LIFETIME_END(UpdateContext->GetHostObject(), DebugInstanceId);
		}
#endif
	}

	void FUAFAnimNode::Reset()
	{
#if DO_CHECK
		checkf(Parent == nullptr, TEXT("Attempting to reset a node that has a parent."));
		checkf(!HasPreUpdated(), TEXT("Attempted to reset a node after PreUpdate has been called. It has already updated and queued its work."));
#endif

		// Detach our children and reset everything
		for (const FUAFAnimNodePtr& Child : Children)
		{
			if (Child)
			{
				Child->ClearParent();
			}
		}
		Children.Reset();

		PreAnimOp = nullptr;
		PostAnimOp = nullptr;
		bIsBlendingOut = false;
		bIsNewlyRelevant = true;

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
		if (ClusterHandle.IsValid())
		{
			FUAFAnimNodeCluster::RemoveChildren(*this);
			ClusterHandle.Reset();
		}
#endif
	}

	int32 FUAFAnimNode::AddChild(FUAFAnimNodePtr&& Child)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry."));

		if (Child)
		{
			checkf(Child->Parent == nullptr, TEXT("Attempting to add a child that already has a parent."));
			Child->SetParent(this);

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
			if (ClusterHandle.IsValid())
			{
				FUAFAnimNodeCluster::RemoveChildren(*this);
			}
#endif
		}

		return Children.Add(MoveTemp(Child));
	}

	int32 FUAFAnimNode::AddChild(const FUAFAnimNodePtr& Child)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry."));

		if (Child)
		{
			checkf(Child->Parent == nullptr, TEXT("Attempting to add a child that already has a parent."));
			Child->SetParent(this);

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
			if (ClusterHandle.IsValid())
			{
				FUAFAnimNodeCluster::RemoveChildren(*this);
			}
#endif
		}

		return Children.Add(Child);
	}

	bool FUAFAnimNode::RemoveChild(const FUAFAnimNodePtr& Child)
	{
#if DO_CHECK
		checkf(!HasPreUpdated(), TEXT("Attempted to remove a child after PreUpdate has been called. Its children have already updated and queued their work."));
#endif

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

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
		if (ClusterHandle.IsValid())
		{
			FUAFAnimNodeCluster::RemoveChildren(*this);
		}
#endif

		const int32 ChildIndex = Children.IndexOfByKey(Child);
		check(ChildIndex != INDEX_NONE);

		Child->ClearParent();

		Children.RemoveAt(ChildIndex, EAllowShrinking::No);
		return true;
	}

	void FUAFAnimNode::RemoveChildAt(int32 ChildIndex)
	{
#if DO_CHECK
		checkf(!HasPreUpdated(), TEXT("Attempted to remove a child after PreUpdate has been called. Its children have already updated and queued their work."));
#endif

		if (FUAFAnimNodePtr& Child = Children[ChildIndex])
		{
			Child->ClearParent();

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
			if (ClusterHandle.IsValid())
			{
				FUAFAnimNodeCluster::RemoveChildren(*this);
			}
#endif
		}

		Children.RemoveAt(ChildIndex, EAllowShrinking::No);
	}

	void FUAFAnimNode::SetChildAt(int32 ChildIndex, const FUAFAnimNodePtr& Child)
	{
		checkf(!Child || !Children.Contains(Child), TEXT("Attempting to add a duplicate child entry."));

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
		bool bTopologyChanged = false;
#endif

		if (FUAFAnimNodePtr& PrevChild = Children[ChildIndex])
		{
#if DO_CHECK
			checkf(!HasPreUpdated(), TEXT("Attempted to replace a child after PreUpdate has been called. Its children have already updated and queued their work."));
#endif

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
			bTopologyChanged = true;
#endif

			PrevChild->ClearParent();
		}

		if (Child)
		{
			checkf(Child->Parent == nullptr, TEXT("Attempting to add a child that already has a parent."));
			Child->SetParent(this);

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
			bTopologyChanged = true;
#endif
		}

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
		if (bTopologyChanged && ClusterHandle.IsValid())
		{
			FUAFAnimNodeCluster::RemoveChildren(*this);
		}
#endif

		Children[ChildIndex] = Child;
	}

	void FUAFAnimNode::ResetChildren()
	{
#if DO_CHECK
		checkf(!HasPreUpdated(), TEXT("Attempted to reset a node after PreUpdate has been called. It has already updated and queued its work."));
#endif

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
		if (ClusterHandle.IsValid())
		{
			FUAFAnimNodeCluster::RemoveChildren(*this);
		}
#endif

		// Detach our children and reset
		for (const FUAFAnimNodePtr& Child : Children)
		{
			if (Child)
			{
				Child->ClearParent();
			}
		}
		Children.Reset();
	}

	void* FUAFAnimNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		const int32 NumChildren = Children.Num();

		// Append our children in bulk in reverse order so that they are traversed in the order added
		int32 AppendIndex = VisitorStack.AddUninitialized(NumChildren);
		for (int32 ChildIndex = NumChildren - 1; ChildIndex >= 0; --ChildIndex)
		{
			VisitorStack[AppendIndex++] = Children[ChildIndex];
		}

		return nullptr;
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

#if DO_CHECK
		checkf(!HasPreUpdated(), TEXT("Attempted to destroy an anim node after PreUpdate has been called. It has already updated and queued its work."));
		bIsPendingDestroy = true;
#endif

		// We queue ourself for destruction to avoid recursive tear down
		UpdateContext->QueueForDestruction(this);
	}

	void* FUAFAnimNode::FindInterfaceImpl(FUAFAnimNodeInterfaceId Id, EUAFAnimNodeSearchMode SearchMode)
	{
		FUAFAnimNodeVisitorStack VisitorStack;
		VisitorStack.Add(this);

		while (!VisitorStack.IsEmpty())
		{
			FUAFAnimNode* AnimNode = VisitorStack.Pop(EAllowShrinking::No);
			if (AnimNode == nullptr) [[unlikely]]
			{
				// Skip null entries
				continue;
			}

			if (void* Result = AnimNode->GetInterface(Id, VisitorStack))
			{
				return Result;
			}

			if (SearchMode == EUAFAnimNodeSearchMode::TraverseModifiers && !AnimNode->bIsModifier)
			{
				// We've encountered a node that isn't a modifier, stop searching
				break;
			}
		}

		// Interface not found
		return nullptr;
	}

#if UAF_TRACE_ENABLED
	FString FUAFAnimNode::GetDebugName() const
	{
		static const FString Name("Anim Node");
		return Name;
	}

	UStruct* FUAFAnimNode::GetDebugStruct() const
	{
		return FUAFAnimNodeData::StaticStruct();
	} 
#endif
}
