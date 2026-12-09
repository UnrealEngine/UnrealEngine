// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include "ObjectTrace.h"
#include "Graph/AnimNext_LODPose.h"
#include "Misc/MemStack.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeCluster.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimOpCore/UAFAnimOpNotifyEvaluator.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOps/UAFSkipAnimOp.h"
#include "UAF/ValueRuntime/InteropUtils.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "UAFAssetInstance.h"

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

			// Previous entry below us in the nodes pending stack
			FUAFUpdateNodeEntry* PrevStackEntry;

			// The stack frame used by this node, assigned when it begins its PreUpdate
			FUAFStackFrame Frame;

			// Child edge weight, to be pushed onto the node weight stack
			float ChildEdgeWeight = 1.0f;

			// Flag to indicate we need to push onto node total weight stack. Only occurs once per weighted edge branch.
			bool bNeedPushChildEdgeWeight = false;

			FUAFUpdateNodeEntry(FUAFAnimNode* Node, EUAFUpdateStep DesiredStep, FUAFUpdateNodeEntry* PrevStackEntry);
		};

		FUAFUpdateNodeEntry::FUAFUpdateNodeEntry(FUAFAnimNode* InNode, EUAFUpdateStep InDesiredStep, FUAFUpdateNodeEntry* InPrevStackEntry)
			: Node(InNode)
			, DesiredStep(InDesiredStep)
			, PrevStackEntry(InPrevStackEntry)
			, Frame()
		{
		}

		// A thread local pointer to the latest update context
		static thread_local FUAFAnimGraphUpdateContext* GCurrentUpdateContext = nullptr;

#if DO_CHECK
		// Debug counter used to enforce invariants
		static std::atomic<uint32> GCurrentAnimNodeUpdateCounter = 1;

		// Simulates the evaluation stack over the AnimOps that an evaluation runs, and reports a list that consumes a
		// pose that is not there, or that does not leave exactly one pose
		static void EnsureExecutedAnimOpsProduceOnePose(TConstArrayView<FUAFAnimOp*> AnimOps)
		{
			int32 NumPoses = 0;
			bool bHasUnderflow = false;

			ForEachExecutedAnimOp(AnimOps, [&NumPoses, &bHasUnderflow](FUAFAnimOp& AnimOp)
			{
				for (const FUAFAnimOp* FlatAnimOp : FlattenAnimOps(&AnimOp))
				{
					NumPoses -= FlatAnimOp->GetNumInputs();
					bHasUnderflow |= NumPoses < 0;
					NumPoses += FlatAnimOp->GetNumOutputs();
				}
			});

			ensureMsgf(!bHasUnderflow, TEXT("The AnimOps that run consume a pose that is not there. Check the counts of the skip AnimOps."));
			ensureMsgf(NumPoses == 1, TEXT("The AnimOps that run should produce a single output, found: %d. Check the counts of the skip AnimOps."), NumPoses);
		}
#endif
	}

	FUAFAnimGraphUpdateContext::FUAFAnimGraphUpdateContext(UObject* InHostObject, FUAFAssetInstance* InVariablesOwner, FUAFAnimNodeReferenceCollector& InGCReferences, float InDeltaTime)
		: PreviousContext(Private::GCurrentUpdateContext)
		, HostObject(InHostObject)
		, VariablesOwner(InVariablesOwner)
		, DeltaTime(InDeltaTime)
		, UpdateDeltaTime(InDeltaTime)
		, StackAllocator()
		, ContextFrame(StackAllocator.PushFrame())
		, GCReferences(InGCReferences)
	{
		Private::GCurrentUpdateContext = this;

		DeltaTimeStackTop.UpdateDeltaTime = InDeltaTime;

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
#if DO_CHECK
		EnsureTraversalStacksAreEmpty();
#endif

		// Destroy any nodes that are pending destruction
		// This happens in two passes to ensure that a node outlives its children. The first time we find a node, we
		// leave it on the stack and call BeginDestroy which detaches its children, queuing them above it. The second
		// time we find it, its children are gone and we can destroy it.
		while (!NodesPendingDestruction.IsEmpty())
		{
			FUAFAnimNode* Node = NodesPendingDestruction.Last();

#if DO_CHECK
			check(Node->bIsPendingDestroy);
#endif

			if (!Node->ConditionalBeginDestroy(*this))
			{
				// We already found this node once, its children are gone
				NodesPendingDestruction.Pop(EAllowShrinking::No);

#if DO_CHECK
				const int32 NumNodesPendingDestruction = NodesPendingDestruction.Num();

				// The node is gone once the ensure below runs, keep what identifies it (a pointer, to avoid allocating)
#if UAF_TRACE_ENABLED
				const UStruct* NodeDebugStruct = Node->GetDebugStruct();
#else
				const UStruct* NodeDebugStruct = nullptr;
#endif
#endif

				delete Node;

#if DO_CHECK
				// Any node queued now was released by the destructor and outlives the node that referenced it
				ensureMsgf(NodesPendingDestruction.Num() == NumNodesPendingDestruction,
					TEXT("An anim node (%ls) released references to other anim nodes in its destructor. Release them in BeginDestroy instead."),
					*GetNameSafe(NodeDebugStruct));
#endif
			}
		}

		StackAllocator.PopFrame(ContextFrame);

		Private::GCurrentUpdateContext = PreviousContext;
	}

	FUAFAnimGraphUpdateContext* FUAFAnimGraphUpdateContext::GetCurrentFromTLS()
	{
		return Private::GCurrentUpdateContext;
	}

	void FUAFAnimGraphUpdateContext::PushPlayRate(float PlayRate)
	{
		// Save our current play rate and push it onto the stack
		PlayRateStackTop.PrevStackEntry = new(StackAllocator) FPlayRateStackEntry(PlayRateStackTop);

#if DO_CHECK
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPreUpdating(), TEXT("Play rate can only be pushed during PreUpdate or outside of the update traversal."));

		PlayRateStackTop.Owner = CurrentActiveNode;
#endif

		// Combine the current play rate with the new one
		PlayRateStackTop.PlayRate *= PlayRate;

		// Update our delta time based on the new play rate
		DeltaTime = UpdateDeltaTime * PlayRateStackTop.PlayRate;
	}

	void FUAFAnimGraphUpdateContext::PushDeltaTime(float InUpdateDeltaTime)
	{
		// Save our current update delta time and push it onto the stack
		DeltaTimeStackTop.PrevStackEntry = new(StackAllocator) FDeltaTimeStackEntry(DeltaTimeStackTop);

#if DO_CHECK
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPreUpdating(), TEXT("Delta time can only be pushed during PreUpdate or outside of the update traversal."));

		DeltaTimeStackTop.Owner = CurrentActiveNode;
#endif

		// Replace the update delta time rather than combining with it, the caller is supplying its own clock
		DeltaTimeStackTop.UpdateDeltaTime = InUpdateDeltaTime;
		UpdateDeltaTime = InUpdateDeltaTime;

		// Any play rate scaling in effect still applies on top of the new delta time
		DeltaTime = UpdateDeltaTime * PlayRateStackTop.PlayRate;
	}

	void FUAFAnimGraphUpdateContext::PopDeltaTime()
	{
#if DO_CHECK
		checkf(DeltaTimeStackTop.PrevStackEntry != nullptr, TEXT("Attempting to pop a delta time when none was pushed."));
		checkf(DeltaTimeStackTop.Owner == CurrentActiveNode, TEXT("Attempting to pop a delta time when the active node isn't the one that pushed it."));
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPostUpdating(), TEXT("Delta time can only be popped during PostUpdate or outside of the update traversal."));
#endif

		// Restore our previous update delta time
		// The memory for our entry will be reclaimed once the stack frame for the node that pushed it is popped
		DeltaTimeStackTop = *DeltaTimeStackTop.PrevStackEntry;
		UpdateDeltaTime = DeltaTimeStackTop.UpdateDeltaTime;

		DeltaTime = UpdateDeltaTime * PlayRateStackTop.PlayRate;
	}

	void FUAFAnimGraphUpdateContext::PopPlayRate()
	{
#if DO_CHECK
		checkf(PlayRateStackTop.PrevStackEntry != nullptr, TEXT("Attempting to pop a play rate when none was pushed."));
		checkf(PlayRateStackTop.Owner == CurrentActiveNode, TEXT("Attempting to pop a play rate when the active node isn't the one that pushed it."));
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPostUpdating(), TEXT("Play rate can only be popped during PostUpdate or outside of the update traversal."));
#endif

		// Restore our previous play rate
		// The memory for our entry will be reclaimed once the stack frame for the node that pushed it is popped
		PlayRateStackTop = *PlayRateStackTop.PrevStackEntry;

		// Update our delta time based on the new play rate
		DeltaTime = UpdateDeltaTime * PlayRateStackTop.PlayRate;
	}

	void FUAFAnimGraphUpdateContext::PushIsBlendingOut(bool bIsBlendingOut)
	{
		// Save our current blending out state and push it onto the stack
		IsBlendingOutStackTop.PrevStackEntry = new(StackAllocator) FIsBlendingOutStackEntry(IsBlendingOutStackTop);

#if DO_CHECK
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPreUpdating(), TEXT("The blending out flag can only be pushed during PreUpdate or outside of the update traversal."));

		IsBlendingOutStackTop.Owner = CurrentActiveNode;
#endif

		// The flag is sticky, a sub-hierarchy that blends out cannot blend back in below
		IsBlendingOutStackTop.bIsBlendingOut |= bIsBlendingOut;
	}

	void FUAFAnimGraphUpdateContext::PopIsBlendingOut()
	{
#if DO_CHECK
		checkf(IsBlendingOutStackTop.PrevStackEntry != nullptr, TEXT("Attempting to pop the blending out flag when none was pushed."));
		checkf(IsBlendingOutStackTop.Owner == CurrentActiveNode, TEXT("Attempting to pop the blending out flag when the active node isn't the one that pushed it."));
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPostUpdating(), TEXT("The blending out flag can only be popped during PostUpdate or outside of the update traversal."));
#endif

		// Restore our previous blending out state
		// The memory for our entry will be reclaimed once the stack frame for the node that pushed it is popped
		IsBlendingOutStackTop = *IsBlendingOutStackTop.PrevStackEntry;
	}

	void FUAFAnimGraphUpdateContext::PushAbsoluteWeight(float TotalWeight)
	{
		// Save the current accumulated weight and push it onto the stack
		WeightStackTop.PrevStackEntry = new(StackAllocator) FWeightStackEntry(WeightStackTop);

#if DO_CHECK
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPreUpdating(), TEXT("A total weight can only be pushed during PreUpdate or outside of the update traversal."));

		WeightStackTop.Owner = CurrentActiveNode;
#endif

		// Replace the accumulated weight. The descendants multiply their edge weights into this value
		WeightStackTop.Weight = TotalWeight;
	}

	void FUAFAnimGraphUpdateContext::PushRelativeWeight(float ChildWeight)
	{
		// Save the current accumulated weight and push it onto the stack
		WeightStackTop.PrevStackEntry = new(StackAllocator) FWeightStackEntry(WeightStackTop);

#if DO_CHECK
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPreUpdating(), TEXT("A relative weight can only be pushed during PreUpdate or outside of the update traversal."));

		WeightStackTop.Owner = CurrentActiveNode;
#endif

		// Combine the parent's accumulated weight with this child's blend weight
		WeightStackTop.Weight *= ChildWeight;
	}

	void FUAFAnimGraphUpdateContext::PopWeight()
	{
#if DO_CHECK
		checkf(WeightStackTop.PrevStackEntry != nullptr, TEXT("Attempting to pop a node weight when none was pushed."));
		checkf(WeightStackTop.Owner == CurrentActiveNode, TEXT("Attempting to pop a node weight when the active node isn't the one that pushed it."));
		checkf(CurrentActiveNode == nullptr || CurrentActiveNode->IsPostUpdating(), TEXT("A node weight can only be popped during PostUpdate or outside of the update traversal."));
#endif

		// Restore the parent's accumulated weight
		// The memory for our entry will be reclaimed once the stack frame for the node that pushed it is popped
		WeightStackTop = *WeightStackTop.PrevStackEntry;
	}

	bool FUAFAnimGraphUpdateContext::CanUseAsset(const UObject* Asset) const
	{
		if (Asset == nullptr)
		{
			return true;
		}

		// Each instance is hosted by the instance of the asset that uses it, so the host chain lists every asset in use
		// above the current node
		for (const FUAFAssetInstance* Instance = VariablesOwner; Instance != nullptr; Instance = Instance->GetHost())
		{
			if (Instance->GetAssetObject() == Asset)
			{
				UE_LOGF(LogAnimation, Warning, "'%ls' outputs a null pose because it is already in use higher in the graph. An asset cannot use itself, directly or through other assets.",
					*GetPathNameSafe(Asset));
				return false;
			}
		}

		return true;
	}

	void FUAFAnimGraphUpdateContext::PushVariablesOwner(FUAFAssetInstance* InVariablesOwner)
	{
		check(InVariablesOwner != nullptr);
		VariablesOwnerStack.Push(VariablesOwner);
		VariablesOwner = InVariablesOwner;
	}

	void FUAFAnimGraphUpdateContext::PopVariablesOwner()
	{
		checkf(!VariablesOwnerStack.IsEmpty(), TEXT("Attempting to pop a variables owner when none was pushed."));
		VariablesOwner = VariablesOwnerStack.Pop(EAllowShrinking::No);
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

#if DO_CHECK
	void FUAFAnimGraphUpdateContext::EnsureTraversalStacksAreEmpty()
	{
		checkf(PlayRateStackTop.PrevStackEntry == nullptr, TEXT("A play rate was pushed and not popped."));
		checkf(IsBlendingOutStackTop.PrevStackEntry == nullptr, TEXT("The blending out flag was pushed and not popped."));
		checkf(WeightStackTop.PrevStackEntry == nullptr, TEXT("A node weight was pushed and not popped."));
		checkf(DeltaTimeStackTop.PrevStackEntry == nullptr, TEXT("A delta time was pushed and not popped."));
	}

	void FUAFAnimGraphUpdateContext::EnsureTraversalStacksArePopped()
	{
		checkf(PlayRateStackTop.PrevStackEntry == nullptr || PlayRateStackTop.Owner != CurrentActiveNode, TEXT("Currently active node pushed a play rate that it did not pop during its PostUpdate."));
		checkf(IsBlendingOutStackTop.PrevStackEntry == nullptr || IsBlendingOutStackTop.Owner != CurrentActiveNode, TEXT("Currently active node pushed the blending out flag that it did not pop during its PostUpdate."));
		checkf(WeightStackTop.PrevStackEntry == nullptr || WeightStackTop.Owner != CurrentActiveNode, TEXT("Currently active node pushed a weight that it did not pop during its PostUpdate."));
		checkf(DeltaTimeStackTop.PrevStackEntry == nullptr || DeltaTimeStackTop.Owner != CurrentActiveNode, TEXT("Currently active node pushed a delta time that it did not pop during its PostUpdate."));
	}

	bool FUAFAnimGraphUpdateContext::IsNodePreUpdating(FUAFAnimNode* AnimNode)
	{
		return AnimNode->IsPreUpdating();
	}

	bool FUAFAnimGraphUpdateContext::IsNodePostUpdating(FUAFAnimNode* AnimNode)
	{
		return AnimNode->IsPostUpdating();
	}
#endif

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	void FUAFAnimGraphUpdateContext::InvalidateInterfaceCaches(const FUAFAnimNode& AnimNode)
	{
		const uint64 Fingerprint = FUAFAnimNodeInterfaceCache::MakeFingerprint(AnimNode);

		// Iterate through all the cached interfaces within our current scope
		// TODO: We can trivially test our Bloom Filters using SIMD
		// TODO: We could aggregate Bloom Filters, say build a new filter by grouping them in chunks of 4
		//       If the chunk doesn't match, we know none of the filters within match either
		for (FUAFAnimNodeInterfaceCache* InterfaceCache : InterfaceCaches)
		{
			if (InterfaceCache->MaybeContainsFingerprint(Fingerprint))
			{
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
				if (!InterfaceCache->Contains(AnimNode))
				{
					UE_LOGF(LogAnimation, Warning, "False positive when invalidating a cached interface query.");
				}
#endif

				// This interface query might have traversed this node, invalidate it just in case
				InterfaceCache->Reset();
			}
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
			else
			{
				// False negatives should never happen
				checkf(!InterfaceCache->Contains(AnimNode), TEXT("False negative when invalidating a cached interface query."));
				checkf(InterfaceCache->InterfacePtr == InterfaceCache->TargetNode->FindInterfaceImpl(InterfaceCache->InterfaceId, InterfaceCache->SearchMode), TEXT("Interface query no longer points to the correct value; it should have been invalidated here."));
			}
#endif
		}
	}
#endif

	TArray<FUAFAnimOp*> UpdateGraph(FUAFAnimGraphUpdateContext& Context, FUAFAnimNode& RootNode)
	{
		using namespace Private;

		SCOPED_NAMED_EVENT(AnimNode_UpdateGraph, FColor::Orange);

		// Our output AnimOps
		// Reserve some space, we'll have at least one
		TArray<FUAFAnimOp*> AnimOps;
		AnimOps.Reserve(32);

		// Nodes read how many AnimOps we appended through the context, see GetNumAnimOps
		const TArray<FUAFAnimOp*>* PreviousAnimOps = Context.AnimOps;
		Context.AnimOps = &AnimOps;

		FUAFStackAllocator& StackAllocator = Context.StackAllocator;

		// Add the graph root to kick start the evaluation process
		FUAFUpdateNodeEntry RootEntry(&RootNode, EUAFUpdateStep::PreUpdate, nullptr);
		FUAFUpdateNodeEntry* NodesPendingUpdateStackTop = &RootEntry;

#if DO_CHECK
		// We simulate the evaluation stack to validate that our AnimOps produce and consume the right amount of inputs
		uint32 NumAnimOpInputs = 0;
#endif

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
		// The cluster hysteresis reads the node count of the update, see GetNumNodesVisited.
		uint32 NumNodesVisited = 0;
#endif

		// Process every node twice: pre-update and post-update
		while (NodesPendingUpdateStackTop != nullptr)
		{
			// Grab the top most entry
			FUAFUpdateNodeEntry* Entry = NodesPendingUpdateStackTop;
			FUAFAnimNode* CurrentNode = Entry->Node;

			// @TODO: CurrentActiveNode needs population for cluster path. Since it is only valid when updatingn having it 
			// stale between non-updating clusters should be fine (So update JIT for use by assigning before node runs update).
			
			// Capture for anything that needs to reach the node being updated (e.g. rig units reading node interfaces)
			Context.CurrentActiveNode = CurrentNode;

			if (Entry->DesiredStep == EUAFUpdateStep::PreUpdate)
			{
#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
				++NumNodesVisited;
#endif
#if DO_CHECK
				checkf(CurrentNode->PreUpdateCounter == CurrentNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
#endif

				// Our node is beginning its update, push a new frame, it'll pop after PostUpdate once it and all its children are done
				// Anything this node allocates can live within its frame (e.g. child entries for traversal, play rate stack, etc)
				Entry->Frame = StackAllocator.PushFrame();

				// Apply this node's blend-edge weight so GetTotalWeight is correct for it and its subtree.
				// Note: Per child edge, so if we have a 100 long chain, then an end branch into two separate 100 long chains. This fires 2x.
				if (Entry->bNeedPushChildEdgeWeight)
				{
					Context.PushRelativeWeight(Entry->ChildEdgeWeight);
				}

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
				// Append our interface caches before we update, that way if we trigger a topology change
				// before we use our cached queries, they'll be invalidated
				Context.NumInterfaceCacheStack.Add(Context.InterfaceCaches.Num());

				if (FUAFAnimNodeInterfaceCache* Cache = CurrentNode->FirstInterfaceCache)
				{
					do
					{
						Context.InterfaceCaches.Add(Cache);

						Cache = Cache->NextCachedInterface;
					} while (Cache != nullptr);
				}

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
				CurrentNode->ValidateInterfaceCaches();
#endif
#endif
				
				// Call PreUpdate before our children have the chance to update
				CurrentNode->PreUpdate(Context);

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
				CurrentNode->ValidateInterfaceCaches();

				for (FUAFAnimNodeInterfaceCache* Cache : Context.InterfaceCaches)
				{
					checkf(Cache->InterfacePtr == Cache->TargetNode->FindInterfaceImpl(Cache->InterfaceId, Cache->SearchMode), TEXT("Interface query no longer points to the correct value; it should have been invalidated."));
				}
#endif

#if DO_CHECK
				CurrentNode->PreUpdateCounter = Context.GetUpdateCounter();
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
					FUAFUpdateNodeEntry* ChildEntry = new(StackAllocator) FUAFUpdateNodeEntry(Child.GetReference(), EUAFUpdateStep::PreUpdate, NodesPendingUpdateStackTop);

					// Only multi-child blends contribute a per-child weight
					if (NumChildren > 1)
					{
						ChildEntry->ChildEdgeWeight = CurrentNode->GetChildBlendWeight(ChildIndex);
						ChildEntry->bNeedPushChildEdgeWeight = true;
					}

					NodesPendingUpdateStackTop = ChildEntry;
				}

				// Break and continue to the next top-most entry
				// It is either a child ready for its pre-update or our current entry ready for its post-update (leaf)
			}
			else
			{
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
				CurrentNode->ValidateInterfaceCaches();
#endif

				// We've already visited this node once, time to post-update
				CurrentNode->PostUpdate(Context);
				
				// Trace timeline data as node values if this node implements IUAFAnimNodeTimeline
				UAF_TRACE_TIMELINE_STATE(Context, CurrentNode);
				UAF_TRACE_ANIMNODE(Context, CurrentNode);

				// If we did a push, then pop to balance PreUpdate as the subtree unwinds
				// Pop while the node is still post-updating, PopWeight checks this
				if (Entry->bNeedPushChildEdgeWeight)
				{
					Context.PopWeight();
				}

#if DO_CHECK
				checkf(CurrentNode->ReferenceCount != 0, TEXT("The last reference to this node was removed during the traversal."));
				CurrentNode->PostUpdateCounter = Context.GetUpdateCounter();
				checkf(CurrentNode->PreUpdateCounter == CurrentNode->PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
				Context.EnsureTraversalStacksArePopped();
				NumAnimOpInputs = CurrentNode->ValidateAnimOps(NumAnimOpInputs);
#endif

				// Append the AnimOps that need to execute after those of our children
				// PostAnimOps are common
				if (FUAFAnimOp* AnimOp = CurrentNode->GetPostAnimOp()) [[likely]]
				{
					AnimOps.Add(AnimOp);
				}

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
				// Trim our interface caches
				const uint32 NumInterfaceCaches = Context.NumInterfaceCacheStack.Pop(EAllowShrinking::No);
				Context.InterfaceCaches.SetNum(NumInterfaceCaches, EAllowShrinking::No);

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
				CurrentNode->ValidateInterfaceCaches();

				for (FUAFAnimNodeInterfaceCache* Cache : Context.InterfaceCaches)
				{
					checkf(Cache->InterfacePtr == Cache->TargetNode->FindInterfaceImpl(Cache->InterfaceId, Cache->SearchMode), TEXT("Interface query no longer points to the correct value; it should have been invalidated."));
				}
#endif
#endif

				// Now that we are done processing this entry, we can pop it
				NodesPendingUpdateStackTop = Entry->PrevStackEntry;

				// This entry and node are no longer used, pop our frame
				StackAllocator.PopFrame(Entry->Frame);

				// Break and continue to the next top-most entry
				// It is either a sibling ready for its post-update or our parent entry ready for its post-update
			}
		}

#if DO_CHECK
		// We've simulated the evaluation stack and the produced/consumed inputs, check that only 1 remains.
		ensureMsgf(NumAnimOpInputs == 1, TEXT("AnimOps should produce a single output, found: %u."), NumAnimOpInputs);

		// The count above covers every AnimOp in the list, the AnimOps that a skip jumps over too. Count again over
		// the AnimOps that an evaluation runs, which proves the skip counts
		Private::EnsureExecutedAnimOpsProduceOnePose(AnimOps);
#endif

		Context.CurrentActiveNode = nullptr;
		Context.AnimOps = PreviousAnimOps;
#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
		Context.NumNodesVisited = NumNodesVisited;
#endif

		return AnimOps;
	}

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
	namespace Private
	{
		// The state of one visit of a cluster, from its first step to its last.
		// FUAFAnimNodeCluster::ActiveWalk points to this walk while the walk is in progress.
		// FUAFAnimNodeCluster::FlushActiveWalk reads the walk through that pointer.
		struct FClusterWalk : public FClusterWalkState
		{
			// The cluster that we visit.
			FUAFAnimNodeCluster* Cluster = nullptr;

			// Members whose Pre step ran and whose Post step did not, one bit for each member index.
			// They form the path from the root of the cluster to the member that runs.
			uint16 OpenMemberBitset = 0;

			// Members that pushed a stack frame in their Pre step.
			uint16 OpenFrameBitset = 0;

			// Members that pushed their edge weight in their Pre step.
			uint16 PushedWeightBitset = 0;

			// The stack frame of each member, from its Pre step to its Post step.
			// Only the members in OpenFrameBitset have one, so the storage is not initialized.
			TTypeCompatibleBytes<FUAFStackFrame> FrameStorage[FUAFAnimNodeCluster::MAX_NODES];

			FUAFStackFrame& GetFrame(uint32 MemberIndex)
			{
				return *FrameStorage[MemberIndex].GetTypedPtr();
			}
		};

		// Represents a node or a cluster during the cluster traversal.
		struct FClusterTraversalEntry
		{
			// The node represented by this entry. For a cluster, its root.
			FUAFAnimNode* Node = nullptr;

			// Previous entry below us in the nodes pending stack.
			FClusterTraversalEntry* PrevStackEntry = nullptr;

			// Set once the entry visits a cluster.
			FClusterWalk* Walk = nullptr;

			// The stack frame of a node that is visited on its own, assigned when it begins its PreUpdate.
			FUAFStackFrame Frame;

			// Child edge weight, to be pushed onto the node weight stack.
			float ChildEdgeWeight = 1.0f;

			// Whether we push ChildEdgeWeight. Only a child of a node with several children does.
			bool bNeedPushChildEdgeWeight = false;

			// Which update step a node that is visited on its own desires next.
			EUAFUpdateStep DesiredStep = EUAFUpdateStep::PreUpdate;

			FClusterTraversalEntry(FUAFAnimNode* InNode, FClusterTraversalEntry* InPrevStackEntry, EUAFUpdateStep InDesiredStep)
				: Node(InNode)
				, PrevStackEntry(InPrevStackEntry)
				, DesiredStep(InDesiredStep)
			{
			}
		};

		// A child edge weight that a member computed right after its PreUpdate, as UpdateGraph does.
		// The traversal keeps it until it reaches the child at a later step.
		struct FPendingEdgeWeight
		{
			const FUAFAnimNode* Child = nullptr;
			float Weight = 1.0f;
		};

		// A child that an open member of an abandoned cluster still has to visit.
		struct FRemainingChild
		{
			FUAFAnimNode* Node = nullptr;

			// The index of the child in the children of its parent, when its edge weight is not queued.
			// INDEX_NONE when the parent queued the edge weight.
			int32 ChildIndex = INDEX_NONE;
		};
	}

	// Runs the cluster traversal. Each node does the same work, in the same order, as with UpdateGraph.
	struct FUAFAnimNodeClusterUpdater
	{
		using FClusterWalk = Private::FClusterWalk;
		using FClusterTraversalEntry = Private::FClusterTraversalEntry;
		using EStepKind = FUAFAnimNodeCluster::EStepKind;

		FUAFAnimNodeClusterUpdater(FUAFAnimGraphUpdateContext& InContext, TArray<FUAFAnimOp*>& InAnimOps)
			: Context(InContext)
			, AnimOps(InAnimOps)
			, bSkipIdleFrames(bSkipIdleAnimNodeClusterFrames)
			, bPrefetch(bPrefetchAnimNodeClusterMembers)
		{
		}

		// See FUAFAnimGraphUpdateContext::GetNumNodesVisited.
		uint32 GetNumNodesVisited() const
		{
			return NumNodesVisited;
		}

		void Run(FUAFAnimNode& RootNode)
		{
			FClusterTraversalEntry RootEntry(&RootNode, nullptr, Private::EUAFUpdateStep::PreUpdate);
			StackTop = &RootEntry;

			while (StackTop != nullptr)
			{
				FClusterTraversalEntry* Entry = StackTop;

				if (Entry->Walk == nullptr && Entry->DesiredStep == Private::EUAFUpdateStep::PreUpdate)
				{
					TryBeginWalk(*Entry);
				}

				if (Entry->Walk != nullptr)
				{
					RunWalk(*Entry);
				}
				else if (Entry->DesiredStep == Private::EUAFUpdateStep::PreUpdate)
				{
					PreUpdateSingleNode(*Entry);
				}
				else
				{
					PostUpdateSingleNode(*Entry);
				}
			}

#if DO_CHECK
			// We've simulated the evaluation stack and the produced/consumed inputs, check that only 1 remains.
			ensureMsgf(NumAnimOpInputs == 1, TEXT("AnimOps should produce a single output, found: %u."), NumAnimOpInputs);

			// The count above covers every AnimOp in the list, the AnimOps that a skip jumps over too.
			// Count again over the AnimOps that an evaluation runs, which proves the skip counts.
			Private::EnsureExecutedAnimOpsProduceOnePose(AnimOps);

			ensureMsgf(PendingEdgeWeights.IsEmpty(), TEXT("The cluster traversal did not visit every child that has an edge weight."));
#endif
		}

	private:
		// Gives the entry a walk over the cluster of its node, and creates the cluster if the node has none.
		// Leaves the entry without a walk if the node cannot be a member, or if it has no child.
		void TryBeginWalk(FClusterTraversalEntry& Entry)
		{
			FUAFAnimNode& Node = *Entry.Node;

			FUAFAnimNodeCluster* Cluster = Node.ClusterHandle.GetCluster();
			checkf(Cluster == nullptr || Node.ClusterHandle.IsOwner(), TEXT("The traversal reached a cluster member that is not the root of its cluster."));

			if (Cluster == nullptr)
			{
				// A cluster of one leaf has nothing to prefetch and costs more cache lines than the node.
				// The leaf can still join the cluster of its parent at an External step.
				if (!FUAFAnimNodeCluster::CanBeMember(Node) || !HasValidChild(Node))
				{
					return;
				}

				Cluster = FUAFAnimNodeCluster::Create(Node);
			}
			else if (Cluster->bIsStale)
			{
				// Members left or changed their children since our last visit, and nothing of the cluster ran yet.
				Cluster->Rebuild();
			}

			// The walk lives in the current stack frame, which is popped only after our visit ends.
			// Default initialization does not clear the frame storage.
			FClusterWalk* Walk = new(Context.StackAllocator) FClusterWalk;
			Walk->Cluster = Cluster;
			Entry.Walk = Walk;

			// The appends of the walk happen in blocks, between External and Children steps.
			// UpdateGraph appends the AnimOp of a step right after the step, so a change of the cached AnimOps first
			// appends the AnimOps of the steps that ran (see FUAFAnimNodeCluster::FlushActiveWalk).
			Walk->AnimOps = &AnimOps;
			checkf(Cluster->ActiveWalk == nullptr, TEXT("A walk of this cluster is already in progress."));
			Cluster->ActiveWalk = Walk;
		}

		// Runs the steps of a cluster until it has to visit an outside subtree, or until it is done.
		void RunWalk(FClusterTraversalEntry& Entry)
		{
			FClusterWalk& Walk = *Entry.Walk;
			FUAFAnimNodeCluster& Cluster = *Walk.Cluster;

			if (Walk.Cursor != 0 && Cluster.bIsStale)
			{
				// The topology of a member changed while we visited an outside subtree.
				AbandonWalk(Entry);
				return;
			}

			if (Walk.Cursor == 0 && bPrefetch)
			{
				// UpdateGraph reaches each node through its parent, so it takes the cache misses on the nodes one after the other.
				// The cluster knows its members and its external children before it visits them, so the cache misses overlap.
				// The root is in cache already.
				for (uint32 MemberIndex = 1; MemberIndex < Cluster.NumNodes; ++MemberIndex)
				{
					FPlatformMisc::Prefetch(Cluster.Nodes[MemberIndex]);
				}

				// The clusters of the external children are the ones from our last visit.
				// A prefetch of a cluster that was released since does no harm.
				// We prefetch the first 256 bytes: the counts, the first members and the start of the packed data.
				FUAFAnimNode* const* Externals = Cluster.GetExternals();
				FUAFAnimNodeCluster* const* ExternalClusters = Cluster.GetExternalClusters();
				for (uint32 ExternalIndex = 0; ExternalIndex < Cluster.NumExternals; ++ExternalIndex)
				{
					FPlatformMisc::Prefetch(Externals[ExternalIndex]);

					if (const FUAFAnimNodeCluster* ExternalCluster = ExternalClusters[ExternalIndex])
					{
						for (int32 Offset = 0; Offset < 256; Offset += PLATFORM_CACHE_LINE_SIZE)
						{
							FPlatformMisc::Prefetch(ExternalCluster, Offset);
						}
					}
				}
			}

			while (Walk.Cursor < Cluster.NumSteps)
			{
				const uint8 Step = Cluster.GetStep(Walk.Cursor);
				const uint32 Index = FUAFAnimNodeCluster::GetStepIndex(Step);

				switch (FUAFAnimNodeCluster::GetStepKind(Step))
				{
				case EStepKind::Pre:
					PreUpdateMember(Entry, Walk, Index);
					Walk.Cursor++;

					if (Cluster.bIsStale && !RebuildDuringWalk(Walk, EStepKind::Pre, Index))
					{
						AbandonWalk(Entry);
						return;
					}

					// UpdateGraph reads the edge weights of the children right after PreUpdate.
					// A member that visits its children with a Children step reads them at that step, which follows at once.
					if ((Cluster.ListsChildrenBitset & (1u << Index)) != 0)
					{
						QueueChildEdgeWeights(*Cluster.Nodes[Index]);
					}
					break;

				case EStepKind::Post:
					PostUpdateMember(Walk, Index);
					Walk.Cursor++;

					if (Cluster.bIsStale && !RebuildDuringWalk(Walk, EStepKind::Post, Index))
					{
						AbandonWalk(Entry);
						return;
					}
					break;

				case EStepKind::External:
				{
					FUAFAnimNode* Child = Cluster.GetExternals()[Index];

					// Append what we ran so far. The child appends after it.
					FlushCachedAnimOps(Walk, Walk.Cursor);

					if (Cluster.CanJoin(*Child, Walk.Cursor))
					{
						// The External step of the child becomes its Pre step, at the same index, and we run it next.
						const uint32 ChildMemberIndex = Cluster.NumNodes;
						Cluster.Join(*Child);
						checkf(Cluster.GetStep(Walk.Cursor) == FUAFAnimNodeCluster::MakeStep(EStepKind::Pre, ChildMemberIndex), TEXT("A node that joins a cluster must be visited at the same step."));
						break;
					}

					// Remember the cluster of the child, so that our next visit can prefetch it.
					// The child forms its cluster after this point on its first visit, so the value is from the last frame.
					{
						FUAFAnimNodeCluster* ChildCluster = Child->ClusterHandle.IsOwner() ? Child->ClusterHandle.GetCluster() : nullptr;
						FUAFAnimNodeCluster*& CachedChildCluster = Cluster.GetExternalClusters()[Index];
						if (CachedChildCluster != ChildCluster)
						{
							CachedChildCluster = ChildCluster;
						}
					}

					Walk.Cursor++;
					Walk.AppendedUpToStep = Walk.Cursor;

					// Visit the child, then come back to the next step.
					PushChildEntry(*Child);
					return;
				}

				case EStepKind::Children:
				{
					FlushCachedAnimOps(Walk, Walk.Cursor);
					Walk.Cursor++;
					Walk.AppendedUpToStep = Walk.Cursor;

					// Visit the children, then come back to the next step.
					if (PushAllChildren(*Cluster.Nodes[Index]))
					{
						return;
					}
					break;
				}
				}
			}

			FlushCachedAnimOps(Walk, Cluster.NumSteps);
			Cluster.ActiveWalk = nullptr;

			// The cluster is done, pop its entry.
			// The frame of the node that queued it reclaims its memory.
			StackTop = Entry.PrevStackEntry;
		}

		// Runs the Pre step of a member. It does what UpdateGraph does for a node before its children.
		void PreUpdateMember(FClusterTraversalEntry& Entry, FClusterWalk& Walk, uint32 MemberIndex)
		{
			FUAFAnimNodeCluster& Cluster = *Walk.Cluster;
			FUAFAnimNode& Node = *Cluster.Nodes[MemberIndex];
			const uint16 MemberBit = static_cast<uint16>(1u << MemberIndex);

			BeginNodeUpdate(Node);
			++NumNodesVisited;

			// A node that overrides neither PreUpdate nor PostUpdate allocates nothing, so it can skip its frame.
			if (!bSkipIdleFrames || ((Cluster.HasPreUpdateBitset | Cluster.HasPostUpdateBitset) & MemberBit) != 0)
			{
				new(Walk.FrameStorage[MemberIndex].GetTypedPtr()) FUAFStackFrame(Context.StackAllocator.PushFrame());
				Walk.OpenFrameBitset |= MemberBit;
			}

			// The root of the cluster gets its edge weight from the entry that queued it.
			// The other members get theirs from their parent, which is a member.
			float EdgeWeight = Entry.ChildEdgeWeight;
			const bool bPushEdgeWeight = MemberIndex == 0 ? Entry.bNeedPushChildEdgeWeight : TakePendingEdgeWeight(Node, EdgeWeight);
			if (bPushEdgeWeight)
			{
				Context.PushRelativeWeight(EdgeWeight);
				Walk.PushedWeightBitset |= MemberBit;
			}

			// The base implementation does nothing, so we skip the call when the node does not override it.
			CallPreUpdate(Node, (Cluster.HasPreUpdateBitset & MemberBit) != 0);

			Walk.OpenMemberBitset |= MemberBit;
		}

		// Runs the Post step of a member. It does what UpdateGraph does for a node after its children.
		void PostUpdateMember(FClusterWalk& Walk, uint32 MemberIndex)
		{
			FUAFAnimNodeCluster& Cluster = *Walk.Cluster;
			FUAFAnimNode& Node = *Cluster.Nodes[MemberIndex];
			const uint16 MemberBit = static_cast<uint16>(1u << MemberIndex);

			// The base implementation does nothing, so we skip the call when the node does not override it.
			CallPostUpdate(Node, (Cluster.HasPostUpdateBitset & MemberBit) != 0, (Walk.PushedWeightBitset & MemberBit) != 0);
			Walk.PushedWeightBitset &= ~MemberBit;

			if ((Walk.OpenFrameBitset & MemberBit) != 0)
			{
				Context.StackAllocator.PopFrame(Walk.GetFrame(MemberIndex));
				Walk.OpenFrameBitset &= ~MemberBit;
			}

			Walk.OpenMemberBitset &= ~MemberBit;
		}

		// Builds the steps again after a member changed the topology of its own cluster.
		// Moves the walk to the same point in the new steps.
		// Returns false if the member that ran left the cluster.
		bool RebuildDuringWalk(FClusterWalk& Walk, EStepKind Kind, uint32 MemberIndex)
		{
			FUAFAnimNodeCluster& Cluster = *Walk.Cluster;
			if (MemberIndex >= Cluster.NumNodes)
			{
				return false;
			}

			// The cached AnimOps are not maintained while the cluster is stale.
			FlushLiveAnimOps(Walk, Walk.Cursor);

			// The members after this one in preorder left.
			// The open members are this member and its ancestors, so none of them left.
			// The steps that remain describe nodes that did not run yet.
			// If the member ran its Pre step and is the last member, no node below it ran.
			// The cluster takes those nodes now.
			// One rebuild then builds the steps, in place of one rebuild for each node that joins.
			if (Kind == EStepKind::Pre && MemberIndex == Cluster.NumNodes - 1u)
			{
				Cluster.AbsorbDescendants(MemberIndex);
			}
			Cluster.Rebuild();

			const int32 StepIndex = Cluster.FindStep(Kind, MemberIndex);
			checkf(StepIndex != INDEX_NONE, TEXT("A member is missing from the steps of its cluster."));

			Walk.Cursor = static_cast<uint32>(StepIndex) + 1;
			Walk.AppendedUpToStep = Walk.Cursor;
			return true;
		}

		// Stops the visit of a cluster whose steps no longer match the tree.
		// Pushes the entries that UpdateGraph would have on its stack at this point, and gives them the rest of the work.
		// Releases the cluster. Its nodes form new clusters later.
		void AbandonWalk(FClusterTraversalEntry& Entry)
		{
			FClusterWalk& Walk = *Entry.Walk;
			FUAFAnimNodeCluster& Cluster = *Walk.Cluster;

			UE_UAF_ANIM_NODE_CLUSTER_LOGF(Display, "[0x%p] Abandoned at step %u", &Cluster, Walk.Cursor);

			FlushLiveAnimOps(Walk, Walk.Cursor);
			Cluster.ActiveWalk = nullptr;

			// The open members form the path from the root of the cluster to the member that ran last, in preorder.
			TArray<uint32, TInlineAllocator<FUAFAnimNodeCluster::MAX_NODES>> Path;
			for (uint32 MemberIndex = 0; MemberIndex < FUAFAnimNodeCluster::MAX_NODES; ++MemberIndex)
			{
				if ((Walk.OpenMemberBitset & (1u << MemberIndex)) != 0)
				{
					Path.Add(MemberIndex);
				}
			}

			// Find the children that each open member still has to visit, in order.
			TArray<TArray<Private::FRemainingChild, TInlineAllocator<4>>, TInlineAllocator<FUAFAnimNodeCluster::MAX_NODES>> RemainingChildren;
			RemainingChildren.SetNum(Path.Num());

			int32 Level = Path.Num() - 1;
			uint32 StepIndex = Walk.Cursor;

			// If the deepest open member just ran its Pre step, it visits its live children, as UpdateGraph would.
			// It did not queue the edge weights of its children yet, so its children read them from it.
			if (Level >= 0 && StepIndex > 0 && Cluster.GetStep(StepIndex - 1) == FUAFAnimNodeCluster::MakeStep(EStepKind::Pre, Path[Level]))
			{
				const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = Cluster.Nodes[Path[Level]]->GetChildren();
				for (int32 ChildIndex = 0; ChildIndex < Children.Num(); ++ChildIndex)
				{
					if (Children[ChildIndex])
					{
						RemainingChildren[Level].Add({ Children[ChildIndex].GetReference(), ChildIndex });
					}
				}

				// Skip the old steps of its subtree, up to and including its Post step.
				const uint8 PostStep = FUAFAnimNodeCluster::MakeStep(EStepKind::Post, Path[Level]);
				while (StepIndex < Cluster.NumSteps && Cluster.GetStep(StepIndex) != PostStep)
				{
					StepIndex++;
				}
				StepIndex++;
				Level--;
			}

			while (StepIndex < Cluster.NumSteps && Level >= 0)
			{
				const uint8 Step = Cluster.GetStep(StepIndex);
				const uint32 Index = FUAFAnimNodeCluster::GetStepIndex(Step);

				switch (FUAFAnimNodeCluster::GetStepKind(Step))
				{
				case EStepKind::Pre:
				{
					// A member child that did not run yet. Skip its subtree.
					RemainingChildren[Level].Add({ Cluster.Nodes[Index], INDEX_NONE });

					uint32 Depth = 1;
					StepIndex++;
					while (Depth != 0 && StepIndex < Cluster.NumSteps)
					{
						const EStepKind SubtreeStepKind = FUAFAnimNodeCluster::GetStepKind(Cluster.GetStep(StepIndex));
						Depth += SubtreeStepKind == EStepKind::Pre ? 1 : 0;
						Depth -= SubtreeStepKind == EStepKind::Post ? 1 : 0;
						StepIndex++;
					}
					break;
				}

				case EStepKind::External:
					RemainingChildren[Level].Add({ Cluster.GetExternals()[Index], INDEX_NONE });
					StepIndex++;
					break;

				case EStepKind::Children:
					// A Children step follows the Pre step of its member, and the branch above skips the subtree of that member.
					checkNoEntry();
					StepIndex++;
					break;

				case EStepKind::Post:
					checkf(Index == Path[Level], TEXT("The steps of a cluster close a member that is not open."));
					Level--;
					StepIndex++;
					break;
				}
			}

			// Pop the cluster entry, and push an entry for each open member, with the children it still has to visit above it.
			// The deeper open members come above the remaining children of their parent.
			StackTop = Entry.PrevStackEntry;

			for (int32 PathIndex = 0; PathIndex < Path.Num(); ++PathIndex)
			{
				const uint32 MemberIndex = Path[PathIndex];
				const uint16 MemberBit = static_cast<uint16>(1u << MemberIndex);
				FUAFAnimNode& Member = *Cluster.Nodes[MemberIndex];

				FClusterTraversalEntry& NodeEntry = PushFallbackEntry(Member, Private::EUAFUpdateStep::PostUpdate);
				if ((Walk.OpenFrameBitset & MemberBit) != 0)
				{
					NodeEntry.Frame = Walk.GetFrame(MemberIndex);
				}
				NodeEntry.bNeedPushChildEdgeWeight = (Walk.PushedWeightBitset & MemberBit) != 0;

				const TArray<Private::FRemainingChild, TInlineAllocator<4>>& Children = RemainingChildren[PathIndex];
				for (int32 RemainingIndex = Children.Num() - 1; RemainingIndex >= 0; --RemainingIndex)
				{
					const Private::FRemainingChild& Child = Children[RemainingIndex];
					FClusterTraversalEntry& ChildEntry = PushFallbackEntry(*Child.Node, Private::EUAFUpdateStep::PreUpdate);
					if (Child.ChildIndex != INDEX_NONE)
					{
						if (Member.GetChildren().Num() > 1)
						{
							ChildEntry.ChildEdgeWeight = Member.GetChildBlendWeight(Child.ChildIndex);
							ChildEntry.bNeedPushChildEdgeWeight = true;
						}
					}
					else
					{
						ChildEntry.bNeedPushChildEdgeWeight = TakePendingEdgeWeight(*Child.Node, ChildEntry.ChildEdgeWeight);
					}
				}
			}

			// The stack frame that holds the walk frees the walk.
			// Release the cluster now, because its steps no longer match the tree.
			FUAFAnimNodeCluster::ReleaseCluster(*Cluster.Nodes[0]);
		}

		// Visits a node that is not in a cluster, before its children. Same as UpdateGraph.
		void PreUpdateSingleNode(FClusterTraversalEntry& Entry)
		{
			FUAFAnimNode& Node = *Entry.Node;

			BeginNodeUpdate(Node);
			++NumNodesVisited;

			// The frame holds what this node and its subtree allocate.
			Entry.Frame = Context.StackAllocator.PushFrame();

			if (Entry.bNeedPushChildEdgeWeight)
			{
				Context.PushRelativeWeight(Entry.ChildEdgeWeight);
			}

			CallPreUpdate(Node, true);

			// PreAnimOps are uncommon.
			if (FUAFAnimOp* AnimOp = Node.GetPreAnimOp()) [[unlikely]]
			{
				AnimOps.Add(AnimOp);
			}

			// The entry stays on the stack for PostUpdate, below the children that it pushes.
			Entry.DesiredStep = Private::EUAFUpdateStep::PostUpdate;

			PushAllChildren(Node);
		}

		// Visits a node that is not in a cluster, after its children. Same as UpdateGraph.
		void PostUpdateSingleNode(FClusterTraversalEntry& Entry)
		{
			FUAFAnimNode& Node = *Entry.Node;

			CallPostUpdate(Node, true, Entry.bNeedPushChildEdgeWeight);

			// PostAnimOps are common.
			if (FUAFAnimOp* AnimOp = Node.GetPostAnimOp()) [[likely]]
			{
				AnimOps.Add(AnimOp);
			}

			StackTop = Entry.PrevStackEntry;

			// A member of an abandoned cluster can come here without a frame of its own.
			if (Entry.Frame.IsValid())
			{
				Context.StackAllocator.PopFrame(Entry.Frame);
			}
		}

		// Starts the update of a node. Same as UpdateGraph.
		void BeginNodeUpdate(FUAFAnimNode& Node)
		{
			// Capture for anything that needs to reach the node being updated (e.g. rig units reading node interfaces).
			Context.CurrentActiveNode = &Node;

#if DO_CHECK
			checkf(Node.PreUpdateCounter == Node.PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
#endif
		}

		// Does what UpdateGraph does around the PreUpdate call of a node.
		// The caller pushes the stack frame and the edge weight first.
		FORCEINLINE void CallPreUpdate(FUAFAnimNode& Node, bool bCallPreUpdate)
		{
			PushInterfaceCaches(Node);

			if (bCallPreUpdate)
			{
				Node.PreUpdate(Context);
			}

			ValidateInterfaceCachesAfterUpdate(Node);

#if DO_CHECK
			Node.PreUpdateCounter = Context.GetUpdateCounter();
#endif
		}

		// Does what UpdateGraph does around the PostUpdate call of a node, up to the append of its PostAnimOp.
		// The caller pops the stack frame after.
		FORCEINLINE void CallPostUpdate(FUAFAnimNode& Node, bool bCallPostUpdate, bool bPopEdgeWeight)
		{
			FUAFAnimNode* const NodePtr = &Node;
			Context.CurrentActiveNode = NodePtr;

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
			Node.ValidateInterfaceCaches();
#endif

			if (bCallPostUpdate)
			{
				Node.PostUpdate(Context);
			}

			// Trace timeline data as node values if this node implements IUAFAnimNodeTimeline.
			UAF_TRACE_TIMELINE_STATE(Context, NodePtr);
			UAF_TRACE_ANIMNODE(Context, NodePtr);

			// PopWeight checks that the node is still post-updating, so we pop before the update counter changes.
			if (bPopEdgeWeight)
			{
				Context.PopWeight();
			}

#if DO_CHECK
			checkf(Node.ReferenceCount != 0, TEXT("The last reference to this node was removed during the traversal."));
			Node.PostUpdateCounter = Context.GetUpdateCounter();
			checkf(Node.PreUpdateCounter == Node.PostUpdateCounter, TEXT("Pre/Post update counters mismatch."));
			Context.EnsureTraversalStacksArePopped();
			NumAnimOpInputs = Node.ValidateAnimOps(NumAnimOpInputs);
#endif

			PopInterfaceCaches(Node);
		}

		// Returns whether the node has at least one child that is not null.
		static bool HasValidChild(const FUAFAnimNode& Node)
		{
			for (const FUAFAnimNodePtr& Child : Node.GetChildren())
			{
				if (Child)
				{
					return true;
				}
			}
			return false;
		}

		// Pushes an entry for each child of the node, in reverse order so that they are visited in the same order they
		// were added. Returns whether we pushed any.
		// The node is a single node or a member with a Children step. No code runs between its PreUpdate and this call,
		// so the edge weights are the ones that UpdateGraph reads.
		bool PushAllChildren(const FUAFAnimNode& Node)
		{
			const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = Node.GetChildren();
			const int32 NumChildren = Children.Num();

			bool bPushedAny = false;
			for (int32 ChildIndex = NumChildren - 1; ChildIndex >= 0; --ChildIndex)
			{
				const FUAFAnimNodePtr& Child = Children[ChildIndex];
				if (!Child) [[unlikely]]
				{
					// Skip null entries.
					continue;
				}

				FClusterTraversalEntry* ChildEntry = new(Context.StackAllocator) FClusterTraversalEntry(Child.GetReference(), StackTop, Private::EUAFUpdateStep::PreUpdate);

				// Only multi-child blends contribute a per-child weight.
				if (NumChildren > 1)
				{
					ChildEntry->ChildEdgeWeight = Node.GetChildBlendWeight(ChildIndex);
					ChildEntry->bNeedPushChildEdgeWeight = true;
				}

				StackTop = ChildEntry;
				bPushedAny = true;
			}

			return bPushedAny;
		}

		// Pushes an entry for a child that a member visits with an External step.
		void PushChildEntry(FUAFAnimNode& Child)
		{
			FClusterTraversalEntry* ChildEntry = new(Context.StackAllocator) FClusterTraversalEntry(&Child, StackTop, Private::EUAFUpdateStep::PreUpdate);
			ChildEntry->bNeedPushChildEdgeWeight = TakePendingEdgeWeight(Child, ChildEntry->ChildEdgeWeight);
			StackTop = ChildEntry;
		}

		// Pushes an entry that outlives the stack frames of the walk that we abandon.
		FClusterTraversalEntry& PushFallbackEntry(FUAFAnimNode& Node, Private::EUAFUpdateStep DesiredStep)
		{
			FClusterTraversalEntry* NodeEntry = FallbackEntries.Add_GetRef(MakeUnique<FClusterTraversalEntry>(&Node, StackTop, DesiredStep)).Get();
			StackTop = NodeEntry;
			return *NodeEntry;
		}

		// Queues the edge weights of the children of a member that lists its children with several children.
		// We queue them in reverse order. The traversal visits the children in order, and it visits the whole subtree of
		// a child before the next child, so the weight of the next child is on top.
		void QueueChildEdgeWeights(const FUAFAnimNode& Node)
		{
			const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = Node.GetChildren();
			const int32 NumChildren = Children.Num();
			if (NumChildren <= 1)
			{
				return;
			}

			for (int32 ChildIndex = NumChildren - 1; ChildIndex >= 0; --ChildIndex)
			{
				if (const FUAFAnimNodePtr& Child = Children[ChildIndex])
				{
					PendingEdgeWeights.Add({ Child.GetReference(), Node.GetChildBlendWeight(ChildIndex) });
				}
			}
		}

		// Finds and removes the edge weight queued for a child, returns whether there is one.
		// Only a parent with several children queues weights, and a parent cannot remove a child after its PreUpdate.
		bool TakePendingEdgeWeight(const FUAFAnimNode& Child, float& OutWeight)
		{
			const FUAFAnimNode* Parent = Child.Parent;
			if (Parent == nullptr || Parent->Children.Num() <= 1)
			{
				return false;
			}

			for (int32 EdgeIndex = PendingEdgeWeights.Num() - 1; EdgeIndex >= 0; --EdgeIndex)
			{
				if (PendingEdgeWeights[EdgeIndex].Child == &Child)
				{
					// Keep the order of the other weights. The weight is on top unless a walk was abandoned.
					OutWeight = PendingEdgeWeights[EdgeIndex].Weight;
					PendingEdgeWeights.RemoveAt(EdgeIndex, EAllowShrinking::No);
					return true;
				}
			}
			return false;
		}

		// Appends the cached AnimOps of the steps that ran since the last append, up to the specified step.
		void FlushCachedAnimOps(FClusterWalk& Walk, uint32 UpToStep)
		{
			const FUAFAnimNodeCluster& Cluster = *Walk.Cluster;
			const uint32 FirstAnimOp = Cluster.GetAnimOpIndexAtStep(Walk.AppendedUpToStep);
			const uint32 EndAnimOp = Cluster.GetAnimOpIndexAtStep(UpToStep);

			if (EndAnimOp > FirstAnimOp)
			{
				AnimOps.Append(&Cluster.GetAnimOps()[FirstAnimOp], EndAnimOp - FirstAnimOp);
			}

			Walk.AppendedUpToStep = UpToStep;
		}

		// Appends the AnimOps of the steps that ran since the last append, read from the nodes, because the cached
		// AnimOps of a stale cluster can be out of date.
		void FlushLiveAnimOps(FClusterWalk& Walk, uint32 UpToStep)
		{
			const FUAFAnimNodeCluster& Cluster = *Walk.Cluster;

			for (uint32 StepIndex = Walk.AppendedUpToStep; StepIndex < UpToStep; ++StepIndex)
			{
				const uint8 Step = Cluster.GetStep(StepIndex);
				FUAFAnimOp* AnimOp = nullptr;

				switch (FUAFAnimNodeCluster::GetStepKind(Step))
				{
				case EStepKind::Pre:
					AnimOp = Cluster.Nodes[FUAFAnimNodeCluster::GetStepIndex(Step)]->GetPreAnimOp();
					break;

				case EStepKind::Post:
					AnimOp = Cluster.Nodes[FUAFAnimNodeCluster::GetStepIndex(Step)]->GetPostAnimOp();
					break;

				default:
					break;
				}

				if (AnimOp != nullptr)
				{
					AnimOps.Add(AnimOp);
				}
			}

			Walk.AppendedUpToStep = UpToStep;
		}

		// Pushes the interface caches of a node before it updates. Same as UpdateGraph.
		// A topology change during the update then invalidates the cached queries.
		void PushInterfaceCaches(FUAFAnimNode& Node)
		{
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
			Context.NumInterfaceCacheStack.Add(Context.InterfaceCaches.Num());

			if (FUAFAnimNodeInterfaceCache* Cache = Node.FirstInterfaceCache)
			{
				do
				{
					Context.InterfaceCaches.Add(Cache);

					Cache = Cache->NextCachedInterface;
				} while (Cache != nullptr);
			}

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
			Node.ValidateInterfaceCaches();
#endif
#endif
		}

		void ValidateInterfaceCachesAfterUpdate(FUAFAnimNode& Node)
		{
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG
			Node.ValidateInterfaceCaches();

			for (FUAFAnimNodeInterfaceCache* Cache : Context.InterfaceCaches)
			{
				checkf(Cache->InterfacePtr == Cache->TargetNode->FindInterfaceImpl(Cache->InterfaceId, Cache->SearchMode), TEXT("Interface query no longer points to the correct value; it should have been invalidated."));
			}
#endif
		}

		// Trims the interface caches of a node after it updates. Same as UpdateGraph.
		void PopInterfaceCaches(FUAFAnimNode& Node)
		{
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
			const uint32 NumInterfaceCaches = Context.NumInterfaceCacheStack.Pop(EAllowShrinking::No);
			Context.InterfaceCaches.SetNum(NumInterfaceCaches, EAllowShrinking::No);

			ValidateInterfaceCachesAfterUpdate(Node);
#endif
		}

		FUAFAnimGraphUpdateContext& Context;
		TArray<FUAFAnimOp*>& AnimOps;

		// The settings for this traversal, read once.
		const bool bSkipIdleFrames;
		const bool bPrefetch;

		// The nodes that the traversal visited, see FUAFAnimGraphUpdateContext::GetNumNodesVisited.
		// It sits in the padding after the settings, so that it moves no field.
		uint32 NumNodesVisited = 0;

		// The top of the stack of pending entries.
		FClusterTraversalEntry* StackTop = nullptr;

		// The edge weights that members queued for their children.
		TArray<Private::FPendingEdgeWeight, TInlineAllocator<16>> PendingEdgeWeights;

		// The entries pushed when we abandon a walk.
		TArray<TUniquePtr<FClusterTraversalEntry>> FallbackEntries;

#if DO_CHECK
		// We simulate the evaluation stack to validate that our AnimOps produce and consume the right amount of inputs.
		uint32 NumAnimOpInputs = 0;
#endif
	};

	TArray<FUAFAnimOp*> UpdateGraphWithClusters(FUAFAnimGraphUpdateContext& Context, FUAFAnimNode& RootNode)
	{
		SCOPED_NAMED_EVENT(AnimNode_UpdateGraph, FColor::Orange);

		// Our output AnimOps
		// Reserve some space, we'll have at least one
		TArray<FUAFAnimOp*> AnimOps;
		AnimOps.Reserve(32);

		// Nodes read how many AnimOps we appended through the context, see GetNumAnimOps
		const TArray<FUAFAnimOp*>* PreviousAnimOps = Context.AnimOps;
		Context.AnimOps = &AnimOps;

		{
			FUAFAnimNodeClusterUpdater Updater(Context, AnimOps);
			Updater.Run(RootNode);
			Context.NumNodesVisited = Updater.GetNumNodesVisited();
		}

		Context.CurrentActiveNode = nullptr;
		Context.AnimOps = PreviousAnimOps;

		return AnimOps;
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

	namespace Private
	{
		// Steps the cluster hysteresis of an instance after an update that visited NumNodesVisited nodes.
		// UpdateGraphOfInstance has a copy of the step for an instance that has no clusters and wants none.
		static void StepClusterHysteresis(FUAFAnimNodeClusterInstanceState& State, uint32 NumNodesVisited, const FUAFAnimNodeClusterHysteresisSettings& Hysteresis)
		{
			// DisableBelowNodes is at most EnableAtNodes, so that the two thresholds never both apply.
			// A count that does not pass the threshold of the current state breaks the run.
			const bool bPastThreshold = State.bWantClusters ? NumNodesVisited < Hysteresis.DisableBelowNodes : NumNodesVisited >= Hysteresis.EnableAtNodes;
			if (!bPastThreshold)
			{
				State.NumUpdatesPastThreshold = 0;
				return;
			}

			++State.NumUpdatesPastThreshold;
			if (State.NumUpdatesPastThreshold >= Hysteresis.NumUpdates)
			{
				State.bWantClusters = !State.bWantClusters;
				State.NumUpdatesPastThreshold = 0;
			}
		}
	}

	TArray<FUAFAnimOp*> Private::UpdateGraphOfInstanceWithNodeCount(FUAFAnimGraphUpdateContext& Context, FUAFAnimNode& RootNode, FUAFAnimNodeClusterInstanceState& State,
		const FUAFAnimNodeClusterHysteresisSettings& Hysteresis)
	{
		check(Hysteresis.EnableAtNodes > 0);

		const bool bUseClusters = bEnableAnimNodeClusters && State.bWantClusters;
		if (!bUseClusters && State.bUsingClusters)
		{
			// A cluster that forms again later starts with no history.
			DestroyClusters(RootNode);
		}
		State.bUsingClusters = bUseClusters;

		// The traversal constructs its result in place, and the return is a move at worst.
		TArray<FUAFAnimOp*> AnimOps = bUseClusters ? UpdateGraphWithClusters(Context, RootNode) : UpdateGraph(Context, RootNode);
		Private::StepClusterHysteresis(State, Context.GetNumNodesVisited(), Hysteresis);
		return AnimOps;
	}
#endif

	FUAFEvaluateValuesArgs::FUAFEvaluateValuesArgs(
		UObject* InHostObject,
		TNonNullPtr<UAbstractSkeletonSetBinding> InSkeletonSetBinding, FName InSkeletonSetName, USkeletalMesh* InSkeletalMesh, int32 InLOD,
		TNonNullPtr<UAbstractSkeletonLabelBinding> InSkeletonLabelBinding,
		const TArray<FUAFAnimOp*>& InAnimOps, const FReferencePose& InReferencePose)
		: HostObject(InHostObject)
		, ReferencePose(InReferencePose)
		, AnimOps(InAnimOps)
		, SkeletonSetBinding(InSkeletonSetBinding)
		, SkeletonLabelBinding(InSkeletonLabelBinding)
		, SkeletalMesh(InSkeletalMesh)
		, SkeletonSetName(InSkeletonSetName)
		, LOD(InLOD)
	{
	}

	void EvaluateAnimOpValues(FUAFAnimOpValueEvaluator& Evaluator, TConstArrayView<FUAFAnimOp*> AnimOps)
	{
		TUAFStack<FPoseValueBundleCoWRef>& EvaluationStack = Evaluator.GetEvaluationStack();

		// The walk jumps over the AnimOps that a skip covers
		ForEachExecutedAnimOp(AnimOps, [&Evaluator, &EvaluationStack](FUAFAnimOp& AnimOp)
		{
			if (EvaluationStack.Num() < AnimOp.GetNumInputs()) [[unlikely]]
			{
				UE_LOGF(LogAnimation, Warning, "Too few inputs provided, AnimOp will be skipped.");
				return;
			}

#if DO_CHECK
			int32 NumStackInputs = EvaluationStack.Num();
#endif

			AnimOp.EvaluateValues(Evaluator);

#if UE_UAF_VALIDATE_MAPPED_VALUES
			Evaluator.ValidateAnimOpOutput(AnimOp);
#endif

#if DO_CHECK
			{
				// Simulate what the AnimOp should have consumed and produced
				const TArray<const FUAFAnimOp*> FlatAnimOps = FlattenAnimOps(&AnimOp);
				for (const FUAFAnimOp* FlatAnimOp : FlatAnimOps)
				{
					// Consume our inputs
					if (ensureMsgf(NumStackInputs >= FlatAnimOp->GetNumInputs(), TEXT("Not enough inputs for this AnimOp to consume.")))
					{
						NumStackInputs -= FlatAnimOp->GetNumInputs();

						// Produce our outputs
						NumStackInputs += FlatAnimOp->GetNumOutputs();
					}
				}

				// Validate that it did what it said it would do
				ensureMsgf(EvaluationStack.Num() == NumStackInputs, TEXT("Unexpected number of evaluation stack entries after AnimOp executed (mismatch between expected behavior of NumInputs/NumOutputs and what the AnimOp actually did)."));
			}
#endif
		});
	}

	// Always fully populates OutputValues. The bind pose is used when AnimOps generate nothing usable or when failing to evaluate.
    // Callers shouldn't prime OutputValues with the bind pose themselves.
	void EvaluateValues(const FUAFEvaluateValuesArgs& Args, FAnimNextGraphLODPose& OutputValues)
	{
		SCOPED_NAMED_EVENT(AnimNode_EvaluateValues, FColor::Orange);

		UObject* HostObject = Args.GetHostObject();
		const UE::UAF::FReferencePose& RefPose = Args.GetReferencePose();
		const TArray<FUAFAnimOp*>& AnimOps = Args.GetAnimOps();
		const int32 LOD = Args.GetLOD();
		UAbstractSkeletonSetBinding* SetBinding = Args.GetSkeletonSetBinding();
		UAbstractSkeletonLabelBinding* LabelBinding = Args.GetSkeletonLabelBinding();
		FName SetName = Args.GetSkeletonSetName();
		USkeletalMesh* SkeletalMesh = Args.GetSkeletalMesh();

		TOptional<FUAFAnimOpValueEvaluationContext> RootContext = FUAFAnimOpValueEvaluationContext::Create(SetBinding, LabelBinding, SkeletalMesh, SetName);
		if (!RootContext.IsSet())
		{
			// Without a named set there is nothing for the AnimOps to produce values against.
			UE_LOGF(LogAnimation, Warning, "Value evaluation could not resolve its named set, the bind pose will be used.");

			OutputValues.LODPose.SetRefPose();
			OutputValues.Curves.Empty();
			OutputValues.Attributes.Empty();

			return;
		}

		FUAFAnimOpValueEvaluator Evaluator(HostObject, MoveTemp(*RootContext), LOD);

#if UAF_TRACE_ENABLED
		Evaluator.DebugContext = Args.DebugContext;
#endif

#if UE_ENABLE_DEBUG_DRAWING
		Evaluator.SetDebugDrawInterface(Args.GetDebugDrawInterface());
#endif

		EvaluateAnimOpValues(Evaluator, AnimOps);

		TUAFStack<FPoseValueBundleCoWRef>& EvaluationStack = Evaluator.GetEvaluationStack();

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
				UE_LOGF(LogAnimation, Verbose, "Value evaluation produced an empty result, the bind pose will be used.");
			}
		}

		FPoseValueBundleStack DefaultValueBundle(Evaluator.GetActiveNamedSet());
		if (BundleToConvert == nullptr)
		{
			DefaultValueBundle.InitPoseWithValueSpace(ExpectedValueSpace);
			BundleToConvert = &DefaultValueBundle;
		}

		ConvertBones(*BundleToConvert, OutputValues.LODPose);
		ConvertCurves(*BundleToConvert, OutputValues.Curves);
		ConvertAttributes(*BundleToConvert, OutputValues.Attributes);
	}

	void EvaluateNotifies(UObject* HostObject, const TArray<FUAFAnimOp*>& AnimOps, FUAFNotifyEvaluationResult& OutResult)
	{
		SCOPED_NAMED_EVENT(AnimNode_EvaluateNotifies, FColor::Orange);

		FUAFAnimOpNotifyEvaluator Evaluator(HostObject, OutResult);

		// The walk jumps over the AnimOps that a skip covers, so their notifies do not fire
		ForEachExecutedAnimOp(AnimOps, [&Evaluator](FUAFAnimOp& AnimOp)
		{
			if (!AnimOp.HasEvaluateNotifies()) [[likely]]
			{
				// We skip AnimOps that don't implement EvaluateNotifies since most of them don't
				return;
			}

			AnimOp.EvaluateNotifies(Evaluator);
		});
	}

	TArray<FUAFSyncContributor> EvaluateSyncContributors(const TArray<FUAFAnimOp*>& AnimOps)
	{
		SCOPED_NAMED_EVENT(AnimNode_EvaluateSyncContributors, FColor::Orange);

		// TODO: Use AnimOps to compute our phase contributors, we'll need them for the next update
		// The loop must use ForEachExecutedAnimOp, as EvaluateNotifies does
		return TArray<FUAFSyncContributor>();
	}
}

#ifdef _MSC_VER
	#pragma warning (pop)
#endif
