// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/UAFAnimNodeCluster.h"

#include "Containers/UnrealString.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#include <atomic>

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
namespace UE::UAF
{
	namespace Private
	{
#if DO_CHECK
		// The number of clusters alive, for tests and debugging
		static std::atomic<int32> GNumLiveAnimNodeClusters = 0;
#endif

		static uint32 CountChildren(const FUAFAnimNode& Node)
		{
			uint32 NumChildren = 0;
			for (const FUAFAnimNodePtr& Child : Node.GetChildren())
			{
				NumChildren += Child.IsValid() ? 1 : 0;
			}
			return NumChildren;
		}
	}

	FUAFAnimNodeCluster::FUAFAnimNodeCluster()
	{
#if DO_CHECK
		Private::GNumLiveAnimNodeClusters.fetch_add(1, std::memory_order_relaxed);
#endif
	}

	FUAFAnimNodeCluster::~FUAFAnimNodeCluster()
	{
#if DO_CHECK
		Private::GNumLiveAnimNodeClusters.fetch_sub(1, std::memory_order_relaxed);
#endif
	}

	FUAFAnimNodeCluster* FUAFAnimNodeCluster::Create(FUAFAnimNode& RootNode)
	{
		checkf(!RootNode.ClusterHandle.IsValid(), TEXT("Node already belongs to a cluster."));
		checkf(CanBeMember(RootNode), TEXT("This node cannot be a member of a cluster."));

		FUAFAnimNodeCluster* Cluster = new FUAFAnimNodeCluster();
		Cluster->AddMember(RootNode);
		Cluster->AbsorbDescendants(0);
		Cluster->Rebuild();

		UE_UAF_ANIM_NODE_CLUSTER_LOGF(Display, "[0x%p] Created by root node [0x%p, %ls]", Cluster, &RootNode, *RootNode.GetDebugName());

		return Cluster;
	}

	void FUAFAnimNodeCluster::ReleaseCluster(FUAFAnimNode& Node)
	{
		checkf(Node.ClusterHandle.IsOwner(), TEXT("Cannot release a cluster for a node that doesn't own it."));

		FUAFAnimNodeCluster* Cluster = Node.ClusterHandle.GetCluster();

		// The walk reads the cluster after the running member returns, and after each outside subtree that it visits.
		// The check covers Reset, the destructor of the root and DestroyClusters during a walk.
		checkf(Cluster->ActiveWalk == nullptr,
			TEXT("Cannot release a cluster while the cluster traversal walks it."));

		UE_UAF_ANIM_NODE_CLUSTER_LOGF(Display, "[0x%p] Released by root node [0x%p, %ls]", Cluster, &Node, *Node.GetDebugName());

		// The members that left before already have no cluster
		for (uint32 MemberIndex = 0; MemberIndex < Cluster->NumNodes; ++MemberIndex)
		{
			Cluster->Nodes[MemberIndex]->ClusterHandle.Reset();
		}

		delete Cluster;
	}

	void FUAFAnimNodeCluster::RemoveChildren(FUAFAnimNode& Node)
	{
		checkf(Node.ClusterHandle.IsValid(), TEXT("Cannot remove children from a node without a cluster."));

		FUAFAnimNodeCluster* Cluster = Node.ClusterHandle.GetCluster();
		const uint32 MemberIndex = Node.ClusterHandle.GetNodeIndex();

		UE_UAF_ANIM_NODE_CLUSTER_LOGF(Display, "[0x%p] Topology change from node [0x%p, %ls]", Cluster, &Node, *Node.GetDebugName());

		// The members after us in preorder are our descendants, and the nodes visited after our subtree. They leave.
		// Our own children changed, so we decide again how we list them.
		Cluster->Truncate(MemberIndex);
		Cluster->PendingDecisionBitset |= static_cast<uint16>(1u << MemberIndex);
	}

	void FUAFAnimNodeCluster::OnPreAnimOpChanged(const FUAFAnimNode& Node, const FUAFAnimOp* PreviousAnimOp)
	{
		checkf(Node.ClusterHandle.IsValid(), TEXT("Cannot set Pre-AnimOp from a node without a cluster."));

		FUAFAnimNodeCluster* Cluster = Node.ClusterHandle.GetCluster();
		if (Cluster->bIsStale)
		{
			// The traversal reads the AnimOps from the nodes until the next rebuild packs them again
			return;
		}

		const uint32 MemberIndex = Node.ClusterHandle.GetNodeIndex();
		const uint8 Slot = Cluster->PreAnimOpSlots[MemberIndex];
		if (PreviousAnimOp != nullptr && Node.PreAnimOp != nullptr && Slot != INVALID_SLOT)
		{
			// The AnimOp is replaced, its slot stays
			Cluster->FlushActiveWalk();
			Cluster->GetAnimOps()[Slot] = Node.PreAnimOp;
		}
		else
		{
			// An AnimOp is added or removed, the packed AnimOps move
			Cluster->FlushActiveWalk();
			Cluster->PackAnimOps();
		}
	}

	void FUAFAnimNodeCluster::OnPostAnimOpChanged(const FUAFAnimNode& Node, const FUAFAnimOp* PreviousAnimOp)
	{
		checkf(Node.ClusterHandle.IsValid(), TEXT("Cannot set Post-AnimOp from a node without a cluster."));

		FUAFAnimNodeCluster* Cluster = Node.ClusterHandle.GetCluster();
		if (Cluster->bIsStale)
		{
			// The traversal reads the AnimOps from the nodes until the next rebuild packs them again
			return;
		}

		const uint32 MemberIndex = Node.ClusterHandle.GetNodeIndex();
		const uint8 Slot = Cluster->PostAnimOpSlots[MemberIndex];
		if (PreviousAnimOp != nullptr && Node.PostAnimOp != nullptr && Slot != INVALID_SLOT)
		{
			// The AnimOp is replaced, its slot stays
			Cluster->FlushActiveWalk();
			Cluster->GetAnimOps()[Slot] = Node.PostAnimOp;
		}
		else
		{
			// An AnimOp is added or removed, the packed AnimOps move
			Cluster->FlushActiveWalk();
			Cluster->PackAnimOps();
		}
	}

	bool FUAFAnimNodeCluster::CanBeMember(const FUAFAnimNode& Node)
	{
		return Node.TopologyChangeRate != EUAFAnimNodeChangeRate::Always;
	}

	const FUAFAnimNodeCluster* FUAFAnimNodeCluster::Find(const FUAFAnimNode& Node)
	{
		return Node.ClusterHandle.GetCluster();
	}

	int32 FUAFAnimNodeCluster::GetMemberIndex(const FUAFAnimNode& Node)
	{
		return Node.ClusterHandle.IsValid() ? static_cast<int32>(Node.ClusterHandle.GetNodeIndex()) : INDEX_NONE;
	}

#if DO_CHECK
	int32 FUAFAnimNodeCluster::GetNumLiveClusters()
	{
		return Private::GNumLiveAnimNodeClusters.load(std::memory_order_relaxed);
	}
#endif

	uint32 FUAFAnimNodeCluster::GetNumHotBytes() const
	{
		// The traversal reads ListsChildrenBitset at each Pre step, and writes ActiveWalk at the start and at the end of each walk.
		// These fields come before the members, so they share the first cache line with the counts.
		static_assert(STRUCT_OFFSET(FUAFAnimNodeCluster, ListsChildrenBitset) < STRUCT_OFFSET(FUAFAnimNodeCluster, Nodes),
			"ListsChildrenBitset must come before Nodes");
		static_assert(STRUCT_OFFSET(FUAFAnimNodeCluster, ActiveWalk) < STRUCT_OFFSET(FUAFAnimNodeCluster, Nodes),
			"ActiveWalk must come before Nodes");
		static_assert(STRUCT_OFFSET(FUAFAnimNodeCluster, Nodes) < PLATFORM_CACHE_LINE_SIZE,
			"The counts, the flags and ActiveWalk must fit in the first cache line");

		const uint32 PackedDataOffset = static_cast<uint32>(PackedData - reinterpret_cast<const uint8*>(this));
		return PackedDataOffset + GetAnimOpsOffset() + NumAnimOps * sizeof(void*);
	}

	FString FUAFAnimNodeCluster::DescribeSteps() const
	{
		FString Result;
		for (uint32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
		{
			const uint8 Step = GetStep(StepIndex);
			const uint32 Index = GetStepIndex(Step);

			if (!Result.IsEmpty())
			{
				Result += TEXT(" ");
			}

			switch (GetStepKind(Step))
			{
			case EStepKind::Pre:		Result += FString::Printf(TEXT("Pre%u"), Index); break;
			case EStepKind::Post:		Result += FString::Printf(TEXT("Post%u"), Index); break;
			case EStepKind::External:	Result += FString::Printf(TEXT("Ext%u"), Index); break;
			case EStepKind::Children:	Result += FString::Printf(TEXT("Children%u"), Index); break;
			}
		}
		return Result;
	}

	void FUAFAnimNodeCluster::Truncate(uint32 LastKeptIndex)
	{
		checkf(LastKeptIndex < NumNodes, TEXT("Cannot keep a member that is not in the cluster."));

		// The cached AnimOps are not maintained while the cluster is stale, so append the ones of the steps that ran now
		if (!bIsStale)
		{
			FlushActiveWalk();
		}

		// Clear the cluster pointer of the members that leave
		for (uint32 MemberIndex = LastKeptIndex + 1; MemberIndex < NumNodes; ++MemberIndex)
		{
			Nodes[MemberIndex]->ClusterHandle.Reset();
		}

		const uint16 KeptMask = static_cast<uint16>((1u << (LastKeptIndex + 1)) - 1);
		ListsChildrenBitset &= KeptMask;
		PendingDecisionBitset &= KeptMask;

		NumNodes = static_cast<uint8>(LastKeptIndex + 1);

		// The steps, the node array and the AnimOps stay as they are until the next rebuild, because the traversal
		// can be in the middle of them
		bIsStale = true;
	}

	bool FUAFAnimNodeCluster::CanJoin(const FUAFAnimNode& Node, uint32 StepIndex) const
	{
		return !bIsStale
			&& NumNodes < MAX_NODES
			&& StepIndex > LastMemberPreStep
			&& !Node.ClusterHandle.IsValid()
			&& CanBeMember(Node);
	}

	void FUAFAnimNodeCluster::Join(FUAFAnimNode& Node)
	{
		checkf(!Node.ClusterHandle.IsValid(), TEXT("Node already belongs to a cluster."));
		checkf(NumNodes < MAX_NODES, TEXT("The cluster is full."));

		UE_UAF_ANIM_NODE_CLUSTER_LOGF(Display, "[0x%p] Adding node [0x%p, %ls]", this, &Node, *Node.GetDebugName());

		const uint32 MemberIndex = AddMember(Node);
		AbsorbDescendants(MemberIndex);

		Rebuild();
	}

	uint32 FUAFAnimNodeCluster::AddMember(FUAFAnimNode& Node)
	{
		checkf(NumNodes < MAX_NODES, TEXT("The cluster is full."));

		const uint32 MemberIndex = NumNodes++;
		Nodes[MemberIndex] = &Node;
		Node.ClusterHandle = FUAFAnimNodeClusterHandle(this, MemberIndex);
		PendingDecisionBitset |= static_cast<uint16>(1u << MemberIndex);
		return MemberIndex;
	}

	bool FUAFAnimNodeCluster::ShouldListChildren(uint32 MemberIndex) const
	{
		// The External steps of the members that already list their children
		uint32 NumExternalSteps = 0;
		for (uint32 OtherMemberIndex = 0; OtherMemberIndex < NumNodes; ++OtherMemberIndex)
		{
			const uint16 OtherMemberBit = static_cast<uint16>(1u << OtherMemberIndex);
			if (OtherMemberIndex == MemberIndex || (ListsChildrenBitset & OtherMemberBit) == 0 || (PendingDecisionBitset & OtherMemberBit) != 0)
			{
				continue;
			}

			for (const FUAFAnimNodePtr& Child : Nodes[OtherMemberIndex]->GetChildren())
			{
				NumExternalSteps += (Child.IsValid() && Child->ClusterHandle.GetCluster() != this) ? 1 : 0;
			}
		}

		const uint32 NumChildren = Private::CountChildren(*Nodes[MemberIndex]);
		return NumChildren != 0 && NumExternalSteps + NumChildren <= MAX_FORMATION_EXTERNALS;
	}

	void FUAFAnimNodeCluster::AbsorbDescendants(uint32 FirstMemberIndex)
	{
		struct FAbsorbCursor
		{
			uint32 MemberIndex;
			int32 NextChildIndex;
		};

		// Each entry of the path is a member, so the path holds at most MAX_NODES entries
		FAbsorbCursor Path[MAX_NODES];
		uint32 PathDepth = 0;
		Path[PathDepth++] = { FirstMemberIndex, 0 };

		while (PathDepth != 0)
		{
			FAbsorbCursor& Cursor = Path[PathDepth - 1];
			const uint16 MemberBit = static_cast<uint16>(1u << Cursor.MemberIndex);

			if ((PendingDecisionBitset & MemberBit) != 0)
			{
				if (ShouldListChildren(Cursor.MemberIndex))
				{
					ListsChildrenBitset |= MemberBit;
				}
				else
				{
					ListsChildrenBitset &= ~MemberBit;
				}
				PendingDecisionBitset &= ~MemberBit;
			}

			if ((ListsChildrenBitset & MemberBit) == 0)
			{
				PathDepth--;
				continue;
			}

			// Take the next child that can join, and visit its subtree before the next child, to keep the preorder
			const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = Nodes[Cursor.MemberIndex]->GetChildren();
			bool bEnteredChild = false;
			while (Cursor.NextChildIndex < Children.Num() && NumNodes < MAX_NODES)
			{
				FUAFAnimNode* Child = Children[Cursor.NextChildIndex++].GetReference();
				if (Child != nullptr && !Child->ClusterHandle.IsValid() && CanBeMember(*Child))
				{
					const uint32 ChildMemberIndex = AddMember(*Child);
					Path[PathDepth++] = { ChildMemberIndex, 0 };
					bEnteredChild = true;
					break;
				}
			}

			if (!bEnteredChild)
			{
				PathDepth--;
			}
		}
	}

	void FUAFAnimNodeCluster::Rebuild()
	{
		NumRebuilds++;

		// Decide how the pending members list their children. A pending member has no member children: it just
		// joined, or the members after it just left. The decision uses the External steps of the whole cluster, so
		// the members that come earlier in the steps keep theirs, and the steps that the traversal already ran stay
		// the same.
		for (uint32 MemberIndex = 0; MemberIndex < NumNodes && PendingDecisionBitset != 0; ++MemberIndex)
		{
			const uint16 MemberBit = static_cast<uint16>(1u << MemberIndex);
			if ((PendingDecisionBitset & MemberBit) == 0)
			{
				continue;
			}

			if (ShouldListChildren(MemberIndex))
			{
				ListsChildrenBitset |= MemberBit;
			}
			else
			{
				ListsChildrenBitset &= ~MemberBit;
			}
			PendingDecisionBitset &= ~MemberBit;
		}
		PendingDecisionBitset = 0;

		// Build the steps with a depth-first walk of the members
		struct FMemberCursor
		{
			uint8 MemberIndex;
			uint8 NextChildIndex;
		};

		FMemberCursor Path[MAX_NODES];
		uint32 PathDepth = 0;

		// Build the steps and the externals on the side, because their places in the packed data depend on their counts
		uint8 NewSteps[MAX_STEPS];
		FUAFAnimNode* NewExternals[MAX_EXTERNALS];
		uint32 NewNumSteps = 0;
		uint32 NewNumExternals = 0;

		uint32 NextMemberIndex = 1;

		NewSteps[NewNumSteps++] = MakeStep(EStepKind::Pre, 0);
		Path[PathDepth++] = { 0, 0 };

		while (PathDepth != 0)
		{
			FMemberCursor& Cursor = Path[PathDepth - 1];
			const FUAFAnimNode* Node = Nodes[Cursor.MemberIndex];
			const uint16 MemberBit = static_cast<uint16>(1u << Cursor.MemberIndex);

			if ((ListsChildrenBitset & MemberBit) == 0)
			{
				// A member that does not list its children has no member children
				if (Private::CountChildren(*Node) != 0)
				{
					NewSteps[NewNumSteps++] = MakeStep(EStepKind::Children, Cursor.MemberIndex);
				}

				NewSteps[NewNumSteps++] = MakeStep(EStepKind::Post, Cursor.MemberIndex);
				PathDepth--;
				continue;
			}

			const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = Node->GetChildren();

			bool bEnteredMember = false;
			while (Cursor.NextChildIndex < Children.Num())
			{
				FUAFAnimNode* Child = Children[Cursor.NextChildIndex++].GetReference();
				if (Child == nullptr)
				{
					continue;
				}

				if (Child->ClusterHandle.GetCluster() == this)
				{
					// Members are in preorder, so the next member we reach is the next one in the array
					const uint32 ChildMemberIndex = Child->ClusterHandle.GetNodeIndex();
					checkf(ChildMemberIndex == NextMemberIndex, TEXT("The members of a cluster are not in depth-first order."));
					NextMemberIndex++;

					NewSteps[NewNumSteps++] = MakeStep(EStepKind::Pre, ChildMemberIndex);
					Path[PathDepth++] = { static_cast<uint8>(ChildMemberIndex), 0 };
					bEnteredMember = true;
					break;
				}

				checkf(NewNumExternals < MAX_EXTERNALS, TEXT("A cluster has more External steps than it can hold."));
				NewExternals[NewNumExternals] = Child;
				NewSteps[NewNumSteps++] = MakeStep(EStepKind::External, NewNumExternals);
				NewNumExternals++;
			}

			if (!bEnteredMember)
			{
				NewSteps[NewNumSteps++] = MakeStep(EStepKind::Post, Cursor.MemberIndex);
				PathDepth--;
			}
		}

		checkf(NextMemberIndex == NumNodes, TEXT("A member of a cluster is not reachable from its root."));
		checkf(NewNumSteps <= MAX_STEPS, TEXT("A cluster has more steps than it can hold."));

		NumSteps = static_cast<uint8>(NewNumSteps);
		NumExternals = static_cast<uint8>(NewNumExternals);

		FUAFAnimNode** PackedExternals = GetExternals();
		FUAFAnimNodeCluster** PackedExternalClusters = GetExternalClusters();
		for (uint32 ExternalIndex = 0; ExternalIndex < NewNumExternals; ++ExternalIndex)
		{
			FUAFAnimNode* External = NewExternals[ExternalIndex];
			PackedExternals[ExternalIndex] = External;
			PackedExternalClusters[ExternalIndex] = External->ClusterHandle.IsOwner() ? External->ClusterHandle.GetCluster() : nullptr;
		}

		uint16* PackedSteps = GetPackedSteps();
		for (uint32 StepIndex = 0; StepIndex < NewNumSteps; ++StepIndex)
		{
			PackedSteps[StepIndex] = NewSteps[StepIndex];
		}

		HasPreUpdateBitset = 0;
		HasPostUpdateBitset = 0;
		for (uint32 MemberIndex = 0; MemberIndex < NumNodes; ++MemberIndex)
		{
			const FUAFAnimNode* Node = Nodes[MemberIndex];
			HasPreUpdateBitset |= static_cast<uint16>(Node->bHasPreUpdate) << MemberIndex;
			HasPostUpdateBitset |= static_cast<uint16>(Node->bHasPostUpdate) << MemberIndex;
		}

		LastMemberPreStep = static_cast<uint8>(FindStep(EStepKind::Pre, NumNodes - 1));
		bIsStale = false;

		PackAnimOps();
	}

	void FUAFAnimNodeCluster::PackAnimOps()
	{
		uint32 NumPackedAnimOps = 0;
		uint16* PackedSteps = GetPackedSteps();
		FUAFAnimOp** AnimOps = GetAnimOps();

		for (uint32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
		{
			// The low byte keeps the kind and the index of the step. The high byte gets the index of the first packed
			// AnimOp at or after the step.
			const uint8 Step = static_cast<uint8>(PackedSteps[StepIndex]);
			PackedSteps[StepIndex] = static_cast<uint16>(Step | (NumPackedAnimOps << STEP_ANIM_OP_SHIFT));

			const uint32 Index = GetStepIndex(Step);

			switch (GetStepKind(Step))
			{
			case EStepKind::Pre:
				if (FUAFAnimOp* AnimOp = Nodes[Index]->PreAnimOp)
				{
					PreAnimOpSlots[Index] = static_cast<uint8>(NumPackedAnimOps);
					AnimOps[NumPackedAnimOps++] = AnimOp;
				}
				else
				{
					PreAnimOpSlots[Index] = INVALID_SLOT;
				}
				break;

			case EStepKind::Post:
				if (FUAFAnimOp* AnimOp = Nodes[Index]->PostAnimOp)
				{
					PostAnimOpSlots[Index] = static_cast<uint8>(NumPackedAnimOps);
					AnimOps[NumPackedAnimOps++] = AnimOp;
				}
				else
				{
					PostAnimOpSlots[Index] = INVALID_SLOT;
				}
				break;

			default:
				break;
			}
		}

		NumAnimOps = static_cast<uint8>(NumPackedAnimOps);
	}

	void FUAFAnimNodeCluster::FlushActiveWalk()
	{
		if (ActiveWalk == nullptr)
		{
			return;
		}

		const uint32 FirstStep = ActiveWalk->AppendedUpToStep;
		const uint32 EndStep = ActiveWalk->Cursor;
		if (EndStep <= FirstStep)
		{
			return;
		}

		const uint32 FirstAnimOp = GetAnimOpIndexAtStep(FirstStep);
		const uint32 EndAnimOp = GetAnimOpIndexAtStep(EndStep);
		if (EndAnimOp > FirstAnimOp)
		{
			ActiveWalk->AnimOps->Append(&GetAnimOps()[FirstAnimOp], EndAnimOp - FirstAnimOp);
		}

		ActiveWalk->AppendedUpToStep = EndStep;
	}

	int32 FUAFAnimNodeCluster::FindStep(EStepKind Kind, uint32 Index) const
	{
		const uint8 Step = MakeStep(Kind, Index);
		for (uint32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
		{
			if (GetStep(StepIndex) == Step)
			{
				return static_cast<int32>(StepIndex);
			}
		}
		return INDEX_NONE;
	}
}
#endif
