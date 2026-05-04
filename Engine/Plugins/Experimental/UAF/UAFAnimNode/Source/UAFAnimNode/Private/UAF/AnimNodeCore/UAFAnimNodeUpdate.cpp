// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include "Animation/AnimCurveUtils.h"
#include "Graph/AnimNext_LODPose.h"
#include "Misc/MemStack.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeCluster.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimOpCore/UAFAnimOpNotifyEvaluator.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/ValueBundle.h"

#ifdef _MSC_VER
	#pragma warning (push)
	#pragma warning (disable : 4146) // unary minus operator applied to unsigned type, result still unsigned
#endif

namespace UE::UAF
{
	namespace Private
	{
		enum class EUAFUpdateStep : uint8
		{
			PreUpdate,
			PostUpdate,
		};

		// Represents a node during the traversal
		struct FUAFUpdateNodeEntry
		{
			// The node represented by this entry
			FUAFAnimNode* Node = nullptr;

			// Which update step we desire next
			// TODO: We could pack 1 bit in the LSB of our Node pointer for this and avoid the padding
			EUAFUpdateStep DesiredStep = EUAFUpdateStep::PreUpdate;

			// These pointers are mutually exclusive
			// An entry is either part of the pending stack, the free list, or neither
			union
			{
				// Next entry in the linked list of free entries
				FUAFUpdateNodeEntry* NextFreeEntry = nullptr;

				// Previous entry below us in the nodes pending stack
				FUAFUpdateNodeEntry* PrevStackEntry;
			};

			FUAFUpdateNodeEntry(FUAFAnimNode* InNode, EUAFUpdateStep InDesiredStep, FUAFUpdateNodeEntry* InPrevStackEntry = nullptr);
		};

		FUAFUpdateNodeEntry::FUAFUpdateNodeEntry(FUAFAnimNode* InNode, EUAFUpdateStep InDesiredStep, FUAFUpdateNodeEntry* InPrevStackEntry)
			: Node(InNode)
			, DesiredStep(InDesiredStep)
			, PrevStackEntry(InPrevStackEntry)
		{
		}

		// A thread local pointer to the latest update context
		static thread_local FUAFAnimGraphUpdateContext* GCurrentUpdateContext = nullptr;

#if DO_CHECK
		// Debug counter used to enforce invariants
		static std::atomic<uint32> GCurrentAnimNodeUpdateCounter = 1;
#endif
	}

	FUAFAnimGraphUpdateContext::FUAFAnimGraphUpdateContext(UObject* InHostObject, FUAFAssetInstance* InVariablesOwner, FUAFAnimNodeReferenceCollector& InGCReferences, float InDeltaTime)
		: PreviousContext(Private::GCurrentUpdateContext)
		, HostObject(InHostObject)
		, VariablesOwner(InVariablesOwner)
		, DeltaTime(InDeltaTime)
		, UpdateDeltaTime(InDeltaTime)
		, GCReferences(InGCReferences)
	{
		Private::GCurrentUpdateContext = this;

#if DO_CHECK
		UpdateCounter = Private::GCurrentAnimNodeUpdateCounter.fetch_add(1, std::memory_order_relaxed);

		if (UpdateCounter == 0)
		{
			// We wrapped around, skip 0 since it is the default value when nodes are constructed
			UpdateCounter = Private::GCurrentAnimNodeUpdateCounter.fetch_add(1, std::memory_order_relaxed);
		}
#endif
	}

	FUAFAnimGraphUpdateContext::~FUAFAnimGraphUpdateContext()
	{
		checkf(PreviousPlayRateStack.IsEmpty(), TEXT("A play rate was pushed and not popped."));

		// Destroy any nodes that are pending destruction
		// Note that this may queue up more nodes for destruction to avoid recursion
		while (!NodesPendingDestruction.IsEmpty())
		{
			FUAFAnimNode* Node = NodesPendingDestruction.Pop(EAllowShrinking::No);

#if DO_CHECK
			check(Node->bIsPendingDestroy);
#endif

			delete Node;
		}

		Private::GCurrentUpdateContext = PreviousContext;
	}

	FUAFAnimGraphUpdateContext* FUAFAnimGraphUpdateContext::GetCurrentFromTLS()
	{
		return Private::GCurrentUpdateContext;
	}

	void FUAFAnimGraphUpdateContext::PushPlayRate(float PlayRate)
	{
		// Save our current play rate
		PreviousPlayRateStack.Push(CurrentPlayRate);

		// Combine the current play rate with the new one
		CurrentPlayRate *= PlayRate;

		// Update our delta time based on the new play rate
		DeltaTime = UpdateDeltaTime * CurrentPlayRate;
	}

	void FUAFAnimGraphUpdateContext::PopPlayRate()
	{
		checkf(!PreviousPlayRateStack.IsEmpty(), TEXT("Attempting to pop a play rate when none was pushed."));

		// Restore our previous play rate
		CurrentPlayRate = PreviousPlayRateStack.Pop(EAllowShrinking::No);

		// Update our delta time based on the new play rate
		DeltaTime = UpdateDeltaTime * CurrentPlayRate;
	}
	void FUAFAnimGraphUpdateContext::SetTargetPhase(float InTargetPhase)
	{
		ensure(!TargetPhase.IsSet());
		TargetPhase.Set(InTargetPhase);
	}

	void FUAFAnimGraphUpdateContext::ClearTargetPhase()
	{
		ensure(TargetPhase.IsSet());
		TargetPhase.Clear();
	}

	bool FUAFAnimGraphUpdateContext::GetTargetPhase(float& OutTargetPhase) const
	{
		if (TargetPhase.IsSet())
		{
			OutTargetPhase = TargetPhase.Get();
			return true;
		}
		else
		{
			return false;
		}
	}	

	void FUAFAnimGraphUpdateContext::QueueForDestruction(FUAFAnimNode* AnimNode)
	{
		NodesPendingDestruction.Push(AnimNode);
	}

	TArray<FUAFAnimOp*> UpdateGraph(FUAFAnimGraphUpdateContext& UpdateContext, FUAFAnimNode& RootNode)
	{
		using namespace Private;

		SCOPED_NAMED_EVENT(AnimNode_UpdateGraph, FColor::Orange);

		FMemStack& MemStack = FMemStack::Get();
		FMemMark Mark(MemStack);

		TArray<FUAFAnimOp*, TMemStackAllocator<>> AnimOps;
		AnimOps.Reserve(32);

		// Add the graph root to kick start the evaluation process
		FUAFUpdateNodeEntry RootEntry(&RootNode, EUAFUpdateStep::PreUpdate);
		FUAFUpdateNodeEntry* NodesPendingUpdateStackTop = &RootEntry;

		// List of free entries we can recycle
		FUAFUpdateNodeEntry* FreeEntryList = nullptr;

		// Process every node twice: pre-update and post-update
		while (NodesPendingUpdateStackTop != nullptr)
		{
			// Grab the top most entry
			FUAFUpdateNodeEntry* Entry = NodesPendingUpdateStackTop;
			FUAFAnimNode* CurrentNode = Entry->Node;

			if (Entry->DesiredStep == EUAFUpdateStep::PreUpdate)
			{
#if DO_CHECK
				checkf(CurrentNode->PreUpdateCounter == CurrentNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
#endif

				UAF_TRACE_ANIMNODE(UpdateContext, CurrentNode);
				
				// Call PreUpdate before our children have the chance to update
				CurrentNode->PreUpdate(UpdateContext);

#if DO_CHECK
				CurrentNode->PreUpdateCounter = UpdateContext.GetUpdateCounter();
#endif

				// Append the AnimOps that need to execute before those of our children
				// PreAnimOps are uncommon
				if (FUAFAnimOp* AnimOp = CurrentNode->GetPreAnimOp()) [[unlikely]]
				{
					AnimOps.Add(AnimOp);
				}

				// Leave our entry on top of the stack, we'll need to call PostUpdate once the children
				// we'll push on top finish
				Entry->DesiredStep = EUAFUpdateStep::PostUpdate;

				// Append our children in reverse order so that they are visited in the same order they were added
				const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = CurrentNode->GetChildren();
				
				const int32 NumChildren = Children.Num();
				for (int32 ChildIndex = NumChildren - 1; ChildIndex >= 0; --ChildIndex)
				{
					const FUAFAnimNodePtr& Child = Children[ChildIndex];
					if (!Child) [[unlikely]]
					{
						// Skip null entries
						continue;
					}

					// Insert our new child on top of the stack
					// Re-use an old entry if we can
					FUAFUpdateNodeEntry* ChildEntry;
					if (FreeEntryList != nullptr) [[likely]]
					{
						// Grab an entry from the free list
						ChildEntry = FreeEntryList;
						FreeEntryList = ChildEntry->NextFreeEntry;

						ChildEntry->Node = Child.GetReference();
						ChildEntry->DesiredStep = EUAFUpdateStep::PreUpdate;
						ChildEntry->PrevStackEntry = NodesPendingUpdateStackTop;
					}
					else
					{
						// Allocate a new entry
						ChildEntry = new(MemStack) FUAFUpdateNodeEntry(Child.GetReference(), EUAFUpdateStep::PreUpdate, NodesPendingUpdateStackTop);
					}

					// Always inherit whether we are blending out
					Child->SetIsBlendingOut(CurrentNode->IsBlendingOut());

					NodesPendingUpdateStackTop = ChildEntry;
				}

				// Break and continue to the next top-most entry
				// It is either a child ready for its pre-update or our current entry ready for its post-update (leaf)
			}
			else
			{
				// We've already visited this node once, time to post-update
				CurrentNode->PostUpdate(UpdateContext);
				
				// Trace timeline data as node values if this node implements IUAFAnimNodeTimeline
				UAF_TRACE_TIMELINE_STATE(UpdateContext, CurrentNode);

#if DO_CHECK
				checkf(CurrentNode->ReferenceCount != 0, TEXT("The last reference to this node was removed during the traversal."));
				CurrentNode->PostUpdateCounter = UpdateContext.GetUpdateCounter();
				checkf(CurrentNode->PreUpdateCounter == CurrentNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
#endif

				// Append the AnimOps that need to execute after those of our children
				// PostAnimOps are common
				if (FUAFAnimOp* AnimOp = CurrentNode->GetPostAnimOp()) [[likely]]
				{
					AnimOps.Add(AnimOp);
				}
#if DO_CHECK
				else
				{
					checkf(Entry->Node->GetNumChildren() != 0, TEXT("Leaf nodes without children must have a PostAnimOp to produce an output."));
				}
#endif

				// Now that we have been visited, we are no longer newly relevant
				CurrentNode->bIsNewlyRelevant = false;

				// Now that we are done processing this entry, we can pop it
				NodesPendingUpdateStackTop = Entry->PrevStackEntry;

				// This entry is no longer used, add it to the free list
				Entry->NextFreeEntry = FreeEntryList;
				FreeEntryList = Entry;

				// Break and continue to the next top-most entry
				// It is either a sibling ready for its post-update or our parent entry ready for its post-update
			}
		}

		// Now that the root has updated, it is no longer newly relevant
		RootNode.bIsNewlyRelevant = false;

		return TArray<FUAFAnimOp*>(AnimOps);	// Copy with an exact size
	}

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
	namespace Private
	{
		// Represents an entry during the update traversal
		struct FUAFUpdateTraversalEntry
		{
			union
			{
				// The node represented by this entry
				FUAFAnimNode* Node = nullptr;

				// The cluster represented by this entry
				FUAFAnimNodeCluster* Cluster;
			};

			// Which update step we desire next
			// TODO: We could pack 1 bit in the LSB of our Node pointer for this and avoid the padding
			EUAFUpdateStep DesiredStep = EUAFUpdateStep::PreUpdate;

			// Whether or not this entry is a cluster
			bool bIsCluster = false;

			// These pointers are mutually exclusive
			// An entry is either part of the pending stack, the free list, or neither
			union
			{
				// Next entry in the linked list of free entries
				FUAFUpdateTraversalEntry* NextFreeEntry = nullptr;

				// Previous entry below us in the nodes pending stack
				FUAFUpdateTraversalEntry* PrevStackEntry;
			};

			FUAFUpdateTraversalEntry() = default;
			FUAFUpdateTraversalEntry(FUAFAnimNode* InNode, EUAFUpdateStep InDesiredStep, FUAFUpdateTraversalEntry* InPrevStackEntry = nullptr);
			FUAFUpdateTraversalEntry(FUAFAnimNodeCluster* InCluster, EUAFUpdateStep InDesiredStep, FUAFUpdateTraversalEntry* InPrevStackEntry = nullptr);
		};

		FUAFUpdateTraversalEntry::FUAFUpdateTraversalEntry(FUAFAnimNode* InNode, EUAFUpdateStep InDesiredStep, FUAFUpdateTraversalEntry* InPrevStackEntry)
			: Node(InNode)
			, DesiredStep(InDesiredStep)
			, bIsCluster(false)
			, PrevStackEntry(InPrevStackEntry)
		{
		}

		FUAFUpdateTraversalEntry::FUAFUpdateTraversalEntry(FUAFAnimNodeCluster* InCluster, EUAFUpdateStep InDesiredStep, FUAFUpdateTraversalEntry* InPrevStackEntry)
			: Cluster(InCluster)
			, DesiredStep(InDesiredStep)
			, bIsCluster(true)
			, PrevStackEntry(InPrevStackEntry)
		{
		}

		struct FUAFUpdateTraversalContext
		{
			FMemStack& MemStack;

			FUAFAnimGraphUpdateContext& UpdateContext;

			TArray<FUAFAnimOp*, TMemStackAllocator<>>& AnimOps;

			FUAFUpdateTraversalEntry* FreeEntryList = nullptr;
			FUAFUpdateTraversalEntry* NodesPendingUpdateStackTop = nullptr;

			FUAFUpdateTraversalContext(FMemStack& InMemStack, FUAFAnimGraphUpdateContext& InUpdateContext, TArray<FUAFAnimOp*, TMemStackAllocator<>>& InAnimOps)
				: MemStack(InMemStack)
				, UpdateContext(InUpdateContext)
				, AnimOps(InAnimOps)
			{
			}
		};
	}

	struct FUAFAnimNodeUpdater
	{
		static void TryAppendNodeToCluster(
			Private::FUAFUpdateTraversalContext& TraversalContext,
			FUAFAnimNodeCluster*& PreviousCluster,
			FUAFAnimNode* CurrentNode)
		{
			using namespace Private;

			if (CurrentNode->TopologyChangeRate != EUAFAnimNodeChangeRate::Always)
			{
				// The topology doesn't always update, add our node to a cluster
				FUAFAnimNodeCluster* Cluster;
				if (PreviousCluster != nullptr && !PreviousCluster->bIsFinal)
				{
					// Previous cluster has room
					Cluster = PreviousCluster;

					// Since this is an existing cluster, we'll be visited for PostUpdate through it
					// Pop our entry from the stack
					FUAFUpdateTraversalEntry* NodeEntry = TraversalContext.NodesPendingUpdateStackTop;
					TraversalContext.NodesPendingUpdateStackTop = NodeEntry->PrevStackEntry;

					// This entry is no longer used, add it to the free list
					NodeEntry->NextFreeEntry = TraversalContext.FreeEntryList;
					TraversalContext.FreeEntryList = NodeEntry;
				}
				else
				{
					// Previous cluster doesn't exist, is full, or our parent isn't the previous node
					// Create a new one
					Cluster = new FUAFAnimNodeCluster();
					PreviousCluster = Cluster;

					// Since this is a new cluster, add it as an entry to ensure we get visited for PostUpdate
					// We can re-use the current entry on top of the stack, it is ours
					check(TraversalContext.NodesPendingUpdateStackTop->Node == CurrentNode);
					FUAFUpdateTraversalEntry* ClusterEntry = TraversalContext.NodesPendingUpdateStackTop;
					ClusterEntry->Cluster = Cluster;
					ClusterEntry->bIsCluster = true;

					UE_UAF_ANIM_NODE_CLUSTER_LOG(Display, TEXT("[0x%p] Creating cluster"), Cluster);
				}

				FUAFAnimNodeCluster::Add(*Cluster, *CurrentNode);
			}
		}

		static void AppendSingleNodeChildren(
			Private::FUAFUpdateTraversalContext& TraversalContext,
			FUAFAnimNode* CurrentNode)
		{
			using namespace Private;

			// Append our children in reverse order so that they are visited in the same order they were added
			const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = CurrentNode->GetChildren();

			const int32 NumChildren = Children.Num();
			for (int32 ChildIndex = NumChildren - 1; ChildIndex >= 0; --ChildIndex)
			{
				const FUAFAnimNodePtr& Child = Children[ChildIndex];
				if (!Child) [[unlikely]]
				{
					// Skip null entries
					continue;
				}

				// Insert our new child on top of the stack
				{
					FUAFUpdateTraversalEntry* ChildEntry;

					// First few append operations are during PreUpdate and we won't have free entries yet
					if (TraversalContext.FreeEntryList != nullptr) [[unlikely]]
					{
						// Grab an entry from the free list
						ChildEntry = TraversalContext.FreeEntryList;
						TraversalContext.FreeEntryList = ChildEntry->NextFreeEntry;
					}
					else
					{
						// Allocate a new entry
						ChildEntry = (FUAFUpdateTraversalEntry*)TraversalContext.MemStack.PushBytes(sizeof(FUAFUpdateTraversalEntry), alignof(FUAFUpdateTraversalEntry));
					}

					ChildEntry->Node = Child.GetReference();
					ChildEntry->bIsCluster = false;
					ChildEntry->DesiredStep = EUAFUpdateStep::PreUpdate;
					ChildEntry->PrevStackEntry = TraversalContext.NodesPendingUpdateStackTop;

					TraversalContext.NodesPendingUpdateStackTop = ChildEntry;
				}

				// Most nodes have a single child
				if (NumChildren == 1) [[likely]]
				{
					// If we had a single child, it inherits our blend weight
					Child->SetTotalWeight(CurrentNode->GetTotalWeight());
				}

				// Always inherit whether we are blending out
				Child->SetIsBlendingOut(CurrentNode->IsBlendingOut());
			}
		}

		static void PreUpdateSingleNode(
			Private::FUAFUpdateTraversalContext& TraversalContext,
			FUAFAnimNodeCluster*& PreviousCluster,
			FUAFAnimNode* CurrentNode)
		{
			using namespace Private;
			UE_UAF_ANIM_NODE_CLUSTER_LOG(Display, TEXT("[0x%p] PreUpdate node (%s)"), CurrentNode, *CurrentNode->GetDebugName());

			FUAFAnimGraphUpdateContext& UpdateContext = TraversalContext.UpdateContext;

#if DO_CHECK
			checkf(CurrentNode->PreUpdateCounter == CurrentNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
#endif

			UAF_TRACE_ANIMNODE(UpdateContext, CurrentNode);

			// Before we update, try to add our node to a cluster
			TryAppendNodeToCluster(TraversalContext, PreviousCluster, CurrentNode);

			// Call PreUpdate before our children have the chance to update
			CurrentNode->PreUpdate(UpdateContext);

#if DO_CHECK
			CurrentNode->PreUpdateCounter = UpdateContext.GetUpdateCounter();
#endif

			// Append the AnimOps that need to execute before those of our children
			// PreAnimOps are uncommon
			if (FUAFAnimOp* AnimOp = CurrentNode->GetPreAnimOp()) [[unlikely]]
			{
				TraversalContext.AnimOps.Add(AnimOp);
			}

			AppendSingleNodeChildren(TraversalContext, CurrentNode);

			// Break and continue to the next top-most entry
			// It is either a child ready for its pre-update or our current entry ready for its post-update (leaf)
		}

		static void TryAppendClusterNodeChildren(
			Private::FUAFUpdateTraversalContext& TraversalContext,
			FUAFAnimNodeCluster* CurrentCluster,
			FUAFAnimNode* AnimNode)
		{
			using namespace Private;

			const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = AnimNode->GetChildren();

			// Append our children in reverse order so that they are visited in the same order they were added
			const int32 NumChildren = Children.Num();
			for (int32 ChildIndex = NumChildren - 1; ChildIndex >= 0; --ChildIndex)
			{
				const FUAFAnimNodePtr& Child = Children[ChildIndex];
				if (!Child) [[unlikely]]
				{
					// Skip null entries
					continue;
				}

				FUAFAnimNodeCluster* ChildCluster = Child->ClusterHandle.GetCluster();
				if (ChildCluster == CurrentCluster)
				{
					// This child belongs within the same cluster as its parent, no need to queue it
					continue;
				}

				// Insert our new child on top of the stack
				{
					FUAFUpdateTraversalEntry* ChildEntry;

					// First few append operations are during PreUpdate and we won't have free entries yet
					if (TraversalContext.FreeEntryList != nullptr) [[unlikely]]
					{
						// Grab an entry from the free list
						ChildEntry = TraversalContext.FreeEntryList;
						TraversalContext.FreeEntryList = ChildEntry->NextFreeEntry;
					}
					else
					{
						// Allocate a new entry
						ChildEntry = (FUAFUpdateTraversalEntry*)TraversalContext.MemStack.PushBytes(sizeof(FUAFUpdateTraversalEntry), alignof(FUAFUpdateTraversalEntry));
					}

					if (ChildCluster != nullptr)
					{
						ChildEntry->Cluster = ChildCluster;
						ChildEntry->bIsCluster = true;
					}
					else
					{
						ChildEntry->Node = Child.GetReference();
						ChildEntry->bIsCluster = false;
					}

					ChildEntry->DesiredStep = EUAFUpdateStep::PreUpdate;
					ChildEntry->PrevStackEntry = TraversalContext.NodesPendingUpdateStackTop;

					TraversalContext.NodesPendingUpdateStackTop = ChildEntry;
				}

				// TODO: How to inherit our blending out flag?
#if 0
				// Always inherit whether we are blending out
				Child->SetIsBlendingOut(AnimNode->IsBlendingOut());
#endif
			}
		}

		static void PreUpdateCluster(
			Private::FUAFUpdateTraversalContext& TraversalContext,
			FUAFAnimNodeCluster* Cluster)
		{
			using namespace Private;
			UE_UAF_ANIM_NODE_CLUSTER_LOG(Display, TEXT("[0x%p] PreUpdate cluster"), Cluster);

			FUAFAnimGraphUpdateContext& UpdateContext = TraversalContext.UpdateContext;

			// This will cache miss, we cannot hide it
			uint32 NumNodes = Cluster->NumNodes;

			// Prefetch 64 bytes ahead in the cluster
			// The first cache line contains the metadata and a few node pointers, the next cache
			// live will cover most of the remaining node pointers
			FPlatformMisc::Prefetch(Cluster, 64);

			{
				// Call PreUpdate on each node except the last
				uint32 NodeIndex = 0;

				// Don't cache the NumNodes as topology can change during the update and our cluster
				// could be updated (nodes could be evicted)
				while (NodeIndex + 1 < NumNodes)
				{
					// Prefetch the next node
					FPlatformMisc::Prefetch(Cluster->Nodes[NodeIndex + 1]);
					FPlatformMisc::Prefetch(Cluster->Nodes[NodeIndex + 1], 64);

					FUAFAnimNode* AnimNode = Cluster->Nodes[NodeIndex];

#if DO_CHECK
					checkf(AnimNode->PreUpdateCounter == AnimNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
#endif

					UE_UAF_ANIM_NODE_CLUSTER_LOG(Display, TEXT("[0x%p] PreUpdate cluster node [0x%p] (%s)"), Cluster, AnimNode, *AnimNode->GetDebugName());
					UAF_TRACE_ANIMNODE(UpdateContext, AnimNode);

					// Call PreUpdate before our children have the chance to update
					AnimNode->PreUpdate(UpdateContext);

#if DO_CHECK
					AnimNode->PreUpdateCounter = UpdateContext.GetUpdateCounter();
#endif

					// Move to the next node and refresh our count as it might have changed if nodes were evicted
					NodeIndex++;
					NumNodes = Cluster->NumNodes;
				}

				// Call PreUpdate on the last node if we haven't updated it above (it could have evicted nodes)
				if (NodeIndex < NumNodes)
				{
					FUAFAnimNode* AnimNode = Cluster->Nodes[NodeIndex];

#if DO_CHECK
					checkf(AnimNode->PreUpdateCounter == AnimNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
#endif

					UAF_TRACE_ANIMNODE(UpdateContext, AnimNode);

					// Call PreUpdate before our children have the chance to update
					AnimNode->PreUpdate(UpdateContext);

#if DO_CHECK
					AnimNode->PreUpdateCounter = UpdateContext.GetUpdateCounter();
#endif

					// No need to refresh NumNodes since the last node of the cluster has nothing to evict
				}
			}

			// Prefetch our PreAnimOp pointers while we append children
			FPlatformMisc::Prefetch(&Cluster->AnimOps[FUAFAnimNodeCluster::PRE_ANIM_OP_INDEX][0]);
			FPlatformMisc::Prefetch(&Cluster->AnimOps[FUAFAnimNodeCluster::PRE_ANIM_OP_INDEX][0], 64);

			const uint32 LastNodeIndex = NumNodes - 1;

			// Push the children of each node with more than 2 children, except the last node
			const uint16 ExcessMask = ~(1 << LastNodeIndex);
			uint32 HasMultipleChildren = ExcessMask & Cluster->HasMultipleChildren;
			while (HasMultipleChildren != 0)
			{
				const uint32 LowestSetBit = HasMultipleChildren & -HasMultipleChildren;
				const uint32 NodeIndex = FMath::CountTrailingZeros(HasMultipleChildren);

				// Mask out the bit we just consumed
				HasMultipleChildren ^= LowestSetBit;

				FUAFAnimNode* AnimNode = Cluster->Nodes[NodeIndex];
				TryAppendClusterNodeChildren(TraversalContext, Cluster, AnimNode);
			}

			// Push the children of our last node
			{
				FUAFAnimNode* AnimNode = Cluster->Nodes[LastNodeIndex];
				TryAppendClusterNodeChildren(TraversalContext, Cluster, AnimNode);
			}

			// Prefetch the top most entry, we'll visit it next
			FPlatformMisc::Prefetch(TraversalContext.NodesPendingUpdateStackTop->Node);

			// Append our PreAnimOps
			TraversalContext.AnimOps.Append(&Cluster->AnimOps[FUAFAnimNodeCluster::PRE_ANIM_OP_INDEX][0], Cluster->NumAnimOps[FUAFAnimNodeCluster::PRE_ANIM_OP_INDEX]);
		}

		static void PostUpdateSingleNode(
			Private::FUAFUpdateTraversalContext& TraversalContext,
			FUAFAnimNode* CurrentNode)
		{
			UE_UAF_ANIM_NODE_CLUSTER_LOG(Display, TEXT("[0x%p] PostUpdate node (%s)"), CurrentNode, *CurrentNode->GetDebugName());

			// We've already visited this node once, time to post-update
			CurrentNode->PostUpdate(TraversalContext.UpdateContext);

#if DO_CHECK
			checkf(CurrentNode->ReferenceCount != 0, TEXT("The last reference to this node was removed during the traversal."));
			CurrentNode->PostUpdateCounter = TraversalContext.UpdateContext.GetUpdateCounter();
			checkf(CurrentNode->PreUpdateCounter == CurrentNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
#endif

			// Append the AnimOps that need to execute after those of our children
			// PostAnimOps are common
			if (FUAFAnimOp* AnimOp = CurrentNode->GetPostAnimOp()) [[likely]]
			{
				TraversalContext.AnimOps.Add(AnimOp);
			}
#if DO_CHECK
			else
			{
				checkf(CurrentNode->GetNumChildren() != 0, TEXT("Leaf nodes without children must have a PostAnimOp to produce an output."));
			}
#endif

			// Now that we have been visited, we are no longer newly relevant
			CurrentNode->bIsNewlyRelevant = false;
		}

		static void PostUpdateCluster(
			Private::FUAFUpdateTraversalContext& TraversalContext,
			FUAFAnimNodeCluster* Cluster)
		{
			using namespace Private;
			UE_UAF_ANIM_NODE_CLUSTER_LOG(Display, TEXT("[0x%p] PostUpdate cluster"), Cluster);

			// Prefetch our PostAnimOp pointers
			FPlatformMisc::Prefetch(&Cluster->AnimOps[FUAFAnimNodeCluster::POST_ANIM_OP_INDEX][0]);
			FPlatformMisc::Prefetch(&Cluster->AnimOps[FUAFAnimNodeCluster::POST_ANIM_OP_INDEX][8]);

			FUAFAnimGraphUpdateContext& UpdateContext = TraversalContext.UpdateContext;

			// PostUpdate could evict nodes, cache the initial count
			// Because we iterate backwards starting at the leaves, eviction is fine
			const uint32 NumNodes = Cluster->NumNodes;

			// Call PostUpdate on nodes that implement it
			const uint16 ExcessMask = ~(1 << NumNodes);
			const uint32 LastNodeIndex = NumNodes - 1;
			uint32 HasPostUpdateBitset = ExcessMask & Cluster->HasPostUpdateBitset;
			while (HasPostUpdateBitset != 0)
			{
				const uint32 LowestSetBit = HasPostUpdateBitset & -HasPostUpdateBitset;

				// Because we call PostUpdate in the opposite order from PreUpdate, our bit set is reversed
				const uint32 NodeIndex = LastNodeIndex - FMath::CountTrailingZeros(HasPostUpdateBitset);

				// Mask out the bit we just consumed
				HasPostUpdateBitset ^= LowestSetBit;

				FUAFAnimNode* AnimNode = Cluster->Nodes[NodeIndex];

				UE_UAF_ANIM_NODE_CLUSTER_LOG(Display, TEXT("[0x%p] PostUpdate cluster node [0x%p] (%s)"), Cluster, AnimNode, *AnimNode->GetDebugName());

				// We've already visited this node once, time to post-update
				AnimNode->PostUpdate(UpdateContext);

				// TODO
#if 0
				// Now that we have been visited, we are no longer newly relevant
				AnimNode->bIsNewlyRelevant = false;
#endif
			}

#if DO_CHECK
			// When checks are enabled, we process each node
			for (uint32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
			{
				FUAFAnimNode* AnimNode = Cluster->Nodes[NodeIndex];

				checkf(AnimNode->ReferenceCount != 0, TEXT("The last reference to this node was removed during the traversal."));
				AnimNode->PostUpdateCounter = UpdateContext.GetUpdateCounter();
				checkf(AnimNode->PreUpdateCounter == AnimNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
				checkf(AnimNode->GetPostAnimOp() || AnimNode->GetNumChildren() != 0, TEXT("Leaf nodes without children must have a PostAnimOp to produce an output."));
			}
#endif

			// Append our PostAnimOps
			TraversalContext.AnimOps.Append(&Cluster->AnimOps[FUAFAnimNodeCluster::POST_ANIM_OP_INDEX][FUAFAnimNodeCluster::MAX_NODES_PER_CLUSTER - Cluster->NumAnimOps[FUAFAnimNodeCluster::POST_ANIM_OP_INDEX]], Cluster->NumAnimOps[FUAFAnimNodeCluster::POST_ANIM_OP_INDEX]);
		}
	};

	TArray<FUAFAnimOp*> UpdateGraphWithClusters(FUAFAnimGraphUpdateContext& UpdateContext, FUAFAnimNode& RootNode)
	{
		using namespace Private;

		SCOPED_NAMED_EVENT(AnimNode_UpdateGraph, FColor::Orange);

		FMemStack& MemStack = FMemStack::Get();
		FMemMark Mark(MemStack);

		TArray<FUAFAnimOp*, TMemStackAllocator<>> AnimOps;
		AnimOps.Reserve(32);

		// Our root always has full weight
		RootNode.SetTotalWeight(1.0f);

		// The last cluster we processed
		FUAFAnimNodeCluster* PreviousCluster = nullptr;

		// Add the graph root to kick start the evaluation process
		FUAFUpdateTraversalEntry RootEntry;
		if (RootNode.ClusterHandle.IsValid())
		{
			PreviousCluster = RootNode.ClusterHandle.GetCluster();
			RootEntry = FUAFUpdateTraversalEntry(PreviousCluster, EUAFUpdateStep::PreUpdate);
		}
		else
		{
			RootEntry = FUAFUpdateTraversalEntry(&RootNode, EUAFUpdateStep::PreUpdate);
		}

		FUAFUpdateTraversalContext TraversalContext(MemStack, UpdateContext, AnimOps);
		TraversalContext.NodesPendingUpdateStackTop = &RootEntry;

		// Process every node twice: pre-update and post-update
		while (TraversalContext.NodesPendingUpdateStackTop != nullptr)
		{
			// Grab the top most entry
			FUAFUpdateTraversalEntry* Entry = TraversalContext.NodesPendingUpdateStackTop;

			if (Entry->DesiredStep == EUAFUpdateStep::PreUpdate)
			{
				// Leave our entry on top of the stack, we'll need to call PostUpdate once the children
				// we'll push on top finish
				Entry->DesiredStep = EUAFUpdateStep::PostUpdate;

				if (Entry->bIsCluster)
				{
					FUAFAnimNodeUpdater::PreUpdateCluster(TraversalContext, Entry->Cluster);
					PreviousCluster = Entry->Cluster;
				}
				else
				{
					FUAFAnimNodeUpdater::PreUpdateSingleNode(TraversalContext, PreviousCluster, Entry->Node);
				}
			}
			else
			{
				if (Entry->bIsCluster)
				{
					FUAFAnimNodeUpdater::PostUpdateCluster(TraversalContext, Entry->Cluster);
				}
				else
				{
					FUAFAnimNodeUpdater::PostUpdateSingleNode(TraversalContext, Entry->Node);
				}

				// Now that we are done processing this entry, we can pop it
				TraversalContext.NodesPendingUpdateStackTop = Entry->PrevStackEntry;

				// This entry is no longer used, add it to the free list
				Entry->NextFreeEntry = TraversalContext.FreeEntryList;
				TraversalContext.FreeEntryList = Entry;

				// Break and continue to the next top-most entry
				// It is either a sibling ready for its post-update or our parent entry ready for its post-update
			}
		}

		// Now that the root has updated, it is no longer newly relevant
		RootNode.bIsNewlyRelevant = false;

		return TArray<FUAFAnimOp*>(AnimOps);	// Copy with an exact size
	}

	void DestroyClusters(FUAFAnimNode& RootNode)
	{
		TArray<FUAFAnimNode*> AnimNodeStack;
		AnimNodeStack.Add(&RootNode);

		while (!AnimNodeStack.IsEmpty())
		{
			FUAFAnimNode* AnimNode = AnimNodeStack.Pop();
			if (AnimNode == nullptr)
			{
				continue;
			}

			if (AnimNode->ClusterHandle.IsOwner())
			{
				FUAFAnimNodeCluster::ReleaseCluster(*AnimNode);
			}
			AnimNode->ClusterHandle.Reset();

			for (FUAFAnimNode* ChildNode : AnimNode->GetChildren())
			{
				AnimNodeStack.Add(ChildNode);
			}
		}
	}
#endif

	FUAFEvaluateValuesArgs::FUAFEvaluateValuesArgs(
		UObject* InHostObject,
		UAbstractSkeletonSetBinding& InSkeletonSetBinding, FName InSkeletonSetName, USkeletalMesh* InSkeletalMesh, int32 InLOD,
		const TArray<FUAFAnimOp*>& InAnimOps, const FReferencePose& InReferencePose)
		: HostObject(InHostObject)
		, ReferencePose(InReferencePose)
		, AnimOps(InAnimOps)
		, SkeletonSetBinding(&InSkeletonSetBinding)
		, SkeletalMesh(InSkeletalMesh)
		, SkeletonSetName(InSkeletonSetName)
		, LOD(InLOD)
	{
	}

	void EvaluateValues(const FUAFEvaluateValuesArgs& Args, FAnimNextGraphLODPose& OutputValues)
	{
		SCOPED_NAMED_EVENT(AnimNode_EvaluateValues, FColor::Orange);

		UObject* HostObject = Args.GetHostObject();
		const UE::UAF::FReferencePose& RefPose = Args.GetReferencePose();
		const TArray<FUAFAnimOp*>& AnimOps = Args.GetAnimOps();
		const int32 LOD = Args.GetLOD();
		UAbstractSkeletonSetBinding* Binding = Args.GetSkeletonSetBinding();
		FName SetName = Args.GetSkeletonSetName();
		USkeletalMesh* SkeletalMesh = Args.GetSkeletalMesh();

		FUAFAnimOpValueEvaluator Evaluator(HostObject, Binding, SkeletalMesh, SetName, LOD);

#if UE_ENABLE_DEBUG_DRAWING
		Evaluator.SetDebugDrawInterface(Args.GetDebugDrawInterface());
#endif

		TUAFStack<FPoseValueBundleCoWRef>& EvaluationStack = Evaluator.GetEvaluationStack();

		for (FUAFAnimOp* AnimOp : AnimOps)
		{
			if (EvaluationStack.Num() < AnimOp->GetNumInputs()) [[unlikely]]
			{
				UE_LOGF(LogAnimation, Warning, "Too few inputs provided, AnimOp will be skipped.");
				continue;
			}

			AnimOp->EvaluateValues(Evaluator);
		}

		const FValueSpace ExpectedValueSpace(EValueSpaceType::Local);
		const FPoseValueBundle* BundleToConvert = nullptr;

		if (!EvaluationStack.IsEmpty()) [[likely]]
		{
			if (EvaluationStack.Num() > 1) [[unlikely]]
			{
				UE_LOGF(LogAnimation, Warning, "Value evaluation produced too many results, first one will be used.");
			}

			const FPoseValueBundleCoWRef* OutputBundleRef = EvaluationStack.Peek();
			const FPoseValueBundle& OutputBundle = OutputBundleRef->Get();
			
			if (!OutputBundle.IsEmpty()) [[likely]]
			{
				if (OutputBundle.GetValueSpace() == ExpectedValueSpace) [[likely]]
				{
					BundleToConvert = &OutputBundle;
				}
				else
				{
					UE_LOGF(LogAnimation, Warning, "Value evaluation produced a result not in local space, the bind pose will be used.");
				}
			}
			else
			{
				UE_LOGF(LogAnimation, Warning, "Value evaluation produced an empty result, the bind pose will be used.");
			}
		}

		FPoseValueBundleStack DefaultValueBundle;
		if (BundleToConvert == nullptr)
		{
			DefaultValueBundle.InitWithValueSpace(ExpectedValueSpace);
			BundleToConvert = &DefaultValueBundle;
		}

		// Attributes should no longer be attached to bones in UAF
		// Attributes should have unique names instead
		// Attach to root for now for backwards compatibility
		const FCompactPoseBoneIndex RootCompactPoseBoneIndex(0);

		// 1. Unbound value maps
		// Processed before bound maps so that bound values take priority on name collision.
		for (auto It = BundleToConvert->GetUnboundValueMaps().CreateConstIterator(); It; ++It)
		{
			const FUnboundValueMap* Map = It.GetMap();
			const UScriptStruct* ValueType = Map->GetValueType();
			const int32 NumValues = Map->Num();

			if (const TUnboundValueMap<FFloatAnimationAttribute>* UnboundFloats = Cast<FFloatAnimationAttribute>(Map))
			{
				// Unbound floats (e.g. facial curves not in the skeleton set binding) must be converted to animation curves.
				const auto GetNameFromIndex = [UnboundFloats](int32 CurveIndex)
					{
						return UnboundFloats->GetName(CurveIndex);
					};

				const auto GetValueFromIndex = [UnboundFloats](int32 CurveIndex)
					{
						return UnboundFloats->GetValue(CurveIndex).Value;
					};

				UE::Anim::FCurveUtils::BuildSorted(OutputValues.Curves, NumValues, GetNameFromIndex, GetValueFromIndex);
			}
			else
			{
				for (int32 ValueIndex = 0; ValueIndex < NumValues; ++ValueIndex)
				{
					const UE::Anim::FAttributeId AttributeId(Map->GetName(ValueIndex), RootCompactPoseBoneIndex);

					uint8* AttributePtr = OutputValues.Attributes.FindOrAdd(ValueType, AttributeId);

					Map->GetValueWithGetter(ValueIndex, [AttributePtr](UScriptStruct* ValueType_, const uint8* ValuePtr)
						{
							ValueType_->CopyScriptStruct(AttributePtr, ValuePtr);
						});
				}
			}
		}

		// 2. Bound value maps (overwrites unbound on name collision)
		for (auto It = BundleToConvert->GetBoundValueMaps().CreateConstIterator(); It; ++It)
		{
			const FBoundValueMap* Map = It.GetMap();
			const FAttributeTypedSetPtr& TypedSet = Map->GetTypedSet();

			if (const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Cast<FBoneTransformAnimationAttribute>(Map))
			{
				const int32 NumPoseLODBones = OutputValues.LODPose.GetNumBones();

				for (int32 LODBoneIndex = 0; LODBoneIndex < NumPoseLODBones; ++LODBoneIndex)
				{
					const int32 SkeletonBoneIndex = RefPose.GetSkeletonBoneIndexFromLODBoneIndex(LODBoneIndex);
					const FAttributeBindingIndex BoneBindingIndex = FAttributeBindingIndex(FSkeletonPoseBoneIndex(SkeletonBoneIndex));
					check(BoneBindingIndex.IsValid());

					const FAttributeSetIndex BoneSetIndex = TypedSet->GetIndex(BoneBindingIndex);
					if (BoneSetIndex.IsValid())
					{
						OutputValues.LODPose.LocalTransformsView[LODBoneIndex] = (*BoneTransforms)[BoneSetIndex].Value;
					}
					else
					{
						// This bone isn't present with the current named set, use the bind pose value instead
						OutputValues.LODPose.LocalTransformsView[LODBoneIndex] = RefPose.GetRefPoseTransform(LODBoneIndex);
					}
				}
			}
			else if (const TBoundValueMap<FFloatAnimationAttribute>* Floats = Cast<FFloatAnimationAttribute>(Map))
			{
				const auto GetNameFromIndex = [&TypedSet](int32 CurveIndex)
					{
						return TypedSet->GetName(FAttributeSetIndex(CurveIndex));
					};

				const auto GetValueFromIndex = [Floats](int32 CurveIndex)
					{
						return (*Floats)[FAttributeSetIndex(CurveIndex)].Value;
					};

				// Build bound floats into a temp and Combine into OutputValues.Curves
				// Bound values override unbound on name collision, unbound-only curves are preserved
				FBlendedHeapCurve TempCurves;
				UE::Anim::FCurveUtils::BuildSorted(TempCurves, Floats->Num(), GetNameFromIndex, GetValueFromIndex);
				OutputValues.Curves.Combine(TempCurves);
			}
			else
			{
				// Everything else, bound overwrites any unbound value with the same AttributeId.
				const UScriptStruct* ValueType = Map->GetValueType();
				const int32 NumAttributes = Map->Num();

				for (FAttributeSetIndex SetIndex(0); SetIndex < NumAttributes; ++SetIndex)
				{
					const UE::Anim::FAttributeId AttributeId(TypedSet->GetName(SetIndex), RootCompactPoseBoneIndex);

					uint8* AttributePtr = OutputValues.Attributes.FindOrAdd(ValueType, AttributeId);

					Map->GetValueWithGetter(SetIndex, [AttributePtr](UScriptStruct* ValueType_, const uint8* ValuePtr)
						{
							ValueType_->CopyScriptStruct(AttributePtr, ValuePtr);
						});
				}
			}
		}
	}

	TArray<FAnimNotifyEventReference> EvaluateNotifies(UObject* HostObject, const TArray<FUAFAnimOp*>& AnimOps)
	{
		SCOPED_NAMED_EVENT(AnimNode_EvaluateNotifies, FColor::Orange);

		FUAFAnimOpNotifyEvaluator Evaluator(HostObject);

		for (FUAFAnimOp* AnimOp : AnimOps)
		{
			if (!AnimOp->HasEvaluateNotifies()) [[likely]]
			{
				// We skip AnimOps that don't implement EvaluateNotifies since most of them don't
				continue;
			}

			AnimOp->EvaluateNotifies(Evaluator);
		}

		return Evaluator.GetNotifies();
	}

	TArray<FUAFSyncContributor> EvaluateSyncContributors(const TArray<FUAFAnimOp*>& AnimOps)
	{
		SCOPED_NAMED_EVENT(AnimNode_EvaluateSyncContributors, FColor::Orange);

		// TODO: Use AnimOps to compute our phase contributors, we'll need them for the next update
		return TArray<FUAFSyncContributor>();
	}
}

#ifdef _MSC_VER
	#pragma warning (pop)
#endif
