// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAF/AnimNodeCore/UAFAnimNodeConfig.h"

#include "Containers/ContainersFwd.h"

#define UE_API UAFANIMNODE_API

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
class FString;

namespace UE::UAF
{
	class FUAFAnimNode;
	struct FUAFAnimOp;

	namespace Private
	{
		// The state of a walk of the cluster traversal that FUAFAnimNodeCluster::FlushActiveWalk reads and updates.
		// UAFAnimNodeCluster.cpp and UAFAnimNodeUpdate.cpp both read this type, so it is in this header.
		struct FClusterWalkState
		{
			// The AnimOps of the update that the walk appends to.
			TArray<FUAFAnimOp*>* AnimOps = nullptr;

			// The step that runs now, or the next step to run between steps.
			// The flush appends the steps before it.
			uint32 Cursor = 0;

			// The steps before this index appended their AnimOps.
			uint32 AppendedUpToStep = 0;
		};
	}

	/**
	 * Caches a region of the anim node tree for the update traversal.
	 * The traversal visits the region from dense arrays, with no traversal entry and no child scan for each member.
	 * It skips the PreUpdate and PostUpdate calls that a member does not override.
	 * It appends the AnimOps of the members from a packed cache.
	 * It prefetches the members and the external children before it visits them.
	 *
	 * A cluster holds up to MAX_NODES members, in depth-first preorder.
	 * Member 0 is the root of the region and owns the cluster.
	 * Each child of a member is a member or an external child.
	 * An external child is the root of another cluster, a node that never joins a cluster, or a node that did not fit.
	 *
	 * The cluster caches a step program, the depth-first walk of its region:
	 *   - Pre(i): the PreUpdate of member i.
	 *   - Post(i): the PostUpdate of member i.
	 *   - External(e): the visit of external child e.
	 *   - Children(i): the visit of all the children of member i, when member i does not list them one by one.
	 * The traversal runs the steps in order.
	 * At an External or Children step, the traversal visits a subtree and then resumes the cluster at the next step.
	 * The updates, the context pushes and the AnimOps happen in the same order as with UpdateGraph.
	 *
	 * Clusters form during the traversal, in depth-first order.
	 * A new cluster, and a node that joins a cluster, take the unvisited nodes below them in preorder while there is room.
	 * At an External step, a child without a cluster joins if the cluster has room.
	 * Otherwise the traversal visits the child on its own, and the child starts its own cluster if it has children.
	 * A member lists its children one by one only if the cluster then has at most MAX_FORMATION_EXTERNALS External steps.
	 * Otherwise the member visits its children with a Children step.
	 *
	 * When the children of a member change, the members after it in preorder leave and the cluster becomes stale.
	 * The traversal keeps the old steps until its next step on a node that is still a member.
	 * Then it builds the steps again from the live tree.
	 * The traversal did not visit the rest of the region yet, so the rebuild does not change the work.
	 * A member can change its own children in its PreUpdate.
	 * It is then the last member, so the cluster takes the nodes below it in the same rebuild.
	 * The other nodes that left join again when the traversal reaches them.
	 *
	 * The data that the traversal reads or writes comes first and is sized to its counts, so a small cluster touches few cache lines.
	 */
	struct alignas(PLATFORM_CACHE_LINE_SIZE) FUAFAnimNodeCluster
	{
		UE_NONCOPYABLE(FUAFAnimNodeCluster);	// We disallow copy/move semantics

		// The most members in a cluster. FUAFAnimNodeClusterHandle stores the member index in 4 bits.
		static constexpr uint32 MAX_NODES = 16;

		// The most External steps that formation creates. Formation decides once for each member whether it lists
		// its children one by one, and it does so only if the cluster then has at most this many External steps.
		static constexpr uint32 MAX_FORMATION_EXTERNALS = 16;

		// The capacity for External steps. When members leave the cluster, each one that was the child of a member
		// that stays becomes an External step, so the count can exceed MAX_FORMATION_EXTERNALS until those nodes
		// join again. It cannot exceed MAX_FORMATION_EXTERNALS + MAX_NODES - 1.
		static constexpr uint32 MAX_EXTERNALS = MAX_FORMATION_EXTERNALS + MAX_NODES;

		// A member has a Pre, a Post and at most one Children step
		static constexpr uint32 MAX_STEPS = 3 * MAX_NODES + MAX_EXTERNALS;

		// A member has at most a PreAnimOp and a PostAnimOp
		static constexpr uint32 MAX_ANIM_OPS = 2 * MAX_NODES;

		// Queries for tests and debugging.

		// Returns the cluster of the node, or null if the node is in no cluster.
		[[nodiscard]] UE_API static const FUAFAnimNodeCluster* Find(const FUAFAnimNode& Node);

		// Returns the index of the node in its cluster, or INDEX_NONE if the node is in no cluster.
		[[nodiscard]] UE_API static int32 GetMemberIndex(const FUAFAnimNode& Node);

#if DO_CHECK
		// The number of clusters alive, for tests and debugging
		[[nodiscard]] UE_API static int32 GetNumLiveClusters();
#endif
		[[nodiscard]] int32 GetNumNodes() const { return NumNodes; }

		// Returns the member at the index, or null if the index is not in [0, GetNumNodes()).
		[[nodiscard]] const FUAFAnimNode* GetNode(int32 MemberIndex) const { return static_cast<uint32>(MemberIndex) < NumNodes ? Nodes[MemberIndex] : nullptr; }

		[[nodiscard]] int32 GetNumSteps() const { return NumSteps; }
		[[nodiscard]] int32 GetNumExternals() const { return NumExternals; }
		[[nodiscard]] bool IsStale() const { return bIsStale; }

		// Returns whether the member implements PreUpdate, or PostUpdate.
		// The index must be in [0, GetNumNodes()).
		[[nodiscard]] bool HasPreUpdate(int32 MemberIndex) const { return (HasPreUpdateBitset & (1u << MemberIndex)) != 0; }
		[[nodiscard]] bool HasPostUpdate(int32 MemberIndex) const { return (HasPostUpdateBitset & (1u << MemberIndex)) != 0; }

		// Returns how many times this cluster built its steps since Create.
		// The count includes the build in Create, the build in each Join, and the builds of a stale cluster.
		// A test compares the count before and after one update.
		[[nodiscard]] int32 GetNumRebuilds() const { return static_cast<int32>(NumRebuilds); }

		// Returns the number of bytes from the start of the cluster to the end of the data that the traversal reads or writes.
		[[nodiscard]] UE_API uint32 GetNumHotBytes() const;

		// Returns the steps as text, e.g. "Pre0 Pre1 Post1 Ext0 Post0"
		[[nodiscard]] UE_API FString DescribeSteps() const;

	private:
		// The functions that change a cluster. Only FUAFAnimNode and the cluster traversal call them, because the
		// traversal relies on the clusters that it formed.

		// Creates a cluster with the specified node as its root, and takes the nodes below it while there is room.
		// The root owns the cluster. Release it with ReleaseCluster.
		static FUAFAnimNodeCluster* Create(FUAFAnimNode& RootNode);

		// Releases the cluster of the specified node.
		// Checks that the node owns the cluster, and that no walk of the cluster traversal is in progress over it.
		static void ReleaseCluster(FUAFAnimNode& Node);

		// Called when the children of the specified member change. The members after it leave the cluster.
		static void RemoveChildren(FUAFAnimNode& Node);

		// Called after the specified member changed its Pre/PostAnimOp, to refresh the cached AnimOps.
		// A stale cluster ignores the call, because its next rebuild packs the AnimOps again.
		// The inline AnimOp setters of FUAFAnimNode call these from other modules, so they are exported.
		UE_API static void OnPreAnimOpChanged(const FUAFAnimNode& Node, const FUAFAnimOp* PreviousAnimOp);
		UE_API static void OnPostAnimOpChanged(const FUAFAnimNode& Node, const FUAFAnimOp* PreviousAnimOp);

		// Returns whether the specified node can ever be a member of a cluster.
		// A node with the Always topology change rate reads GetNumAnimOps, which is exact only outside a cluster.
		[[nodiscard]] static bool CanBeMember(const FUAFAnimNode& Node);

		enum class EStepKind : uint8
		{
			Pre = 0,
			Post = 1,
			External = 2,
			Children = 3,
		};

		// A step is stored in 16 bits. The low byte holds the kind and the index, the high byte holds the index of the
		// first packed AnimOp at or after the step, so the traversal finds the AnimOps to append from the steps alone.
		static constexpr uint32 STEP_KIND_SHIFT = 6;
		static constexpr uint32 STEP_INDEX_MASK = 0x3F;
		static constexpr uint32 STEP_ANIM_OP_SHIFT = 8;
		static constexpr uint8 INVALID_SLOT = 0xFF;

		// The capacity of the packed data: the external children and their clusters, the steps, the AnimOps
		static constexpr uint32 PACKED_DATA_SIZE = MAX_EXTERNALS * 2 * sizeof(void*) + MAX_STEPS * sizeof(uint16) + MAX_ANIM_OPS * sizeof(void*);

		static_assert(MAX_NODES <= 16, "FUAFAnimNodeClusterHandle stores the member index in 4 bits, and the bit sets are 16 bits");
		static_assert(MAX_EXTERNALS <= STEP_INDEX_MASK + 1, "A step stores its index in 6 bits");
		static_assert(MAX_STEPS < 256 && MAX_ANIM_OPS < 256, "Step and AnimOp indices are stored in 8 bits");

		FUAFAnimNodeCluster();
		~FUAFAnimNodeCluster();

		static uint8 MakeStep(EStepKind Kind, uint32 Index)
		{
			return static_cast<uint8>((static_cast<uint32>(Kind) << STEP_KIND_SHIFT) | Index);
		}

		static EStepKind GetStepKind(uint8 Step)
		{
			return static_cast<EStepKind>(Step >> STEP_KIND_SHIFT);
		}

		static uint32 GetStepIndex(uint8 Step)
		{
			return Step & STEP_INDEX_MASK;
		}

		// The packed arrays. Their places depend on NumExternals and NumSteps, which change only in Rebuild.
		FUAFAnimNode** GetExternals() { return reinterpret_cast<FUAFAnimNode**>(PackedData); }
		FUAFAnimNode* const* GetExternals() const { return reinterpret_cast<FUAFAnimNode* const*>(PackedData); }

		// The cluster of each external child when we last visited it. Used only to prefetch, so it can be out of date.
		FUAFAnimNodeCluster** GetExternalClusters() { return reinterpret_cast<FUAFAnimNodeCluster**>(PackedData + NumExternals * sizeof(void*)); }

		uint16* GetPackedSteps() { return reinterpret_cast<uint16*>(PackedData + NumExternals * 2 * sizeof(void*)); }
		const uint16* GetPackedSteps() const { return reinterpret_cast<const uint16*>(PackedData + NumExternals * 2 * sizeof(void*)); }

		FUAFAnimOp** GetAnimOps() { return reinterpret_cast<FUAFAnimOp**>(PackedData + GetAnimOpsOffset()); }
		FUAFAnimOp* const* GetAnimOps() const { return reinterpret_cast<FUAFAnimOp* const*>(PackedData + GetAnimOpsOffset()); }

		uint32 GetAnimOpsOffset() const
		{
			const uint32 EndOfSteps = NumExternals * 2 * sizeof(void*) + NumSteps * sizeof(uint16);
			return (EndOfSteps + sizeof(void*) - 1) & ~static_cast<uint32>(sizeof(void*) - 1);
		}

		// Returns the step at the specified index
		uint8 GetStep(uint32 StepIndex) const
		{
			return static_cast<uint8>(GetPackedSteps()[StepIndex]);
		}

		// Returns the index of the first packed AnimOp at or after the specified step, or NumAnimOps at the end
		uint32 GetAnimOpIndexAtStep(uint32 StepIndex) const
		{
			return StepIndex < NumSteps ? (GetPackedSteps()[StepIndex] >> STEP_ANIM_OP_SHIFT) : NumAnimOps;
		}

		// Removes the members after the specified member. The cluster becomes stale.
		void Truncate(uint32 LastKeptIndex);

		// Returns whether the specified node can join this cluster from the External step at the specified index
		[[nodiscard]] bool CanJoin(const FUAFAnimNode& Node, uint32 StepIndex) const;

		// Appends the specified node as a member, takes the nodes below it while there is room, and builds the steps again.
		// The External step of the node becomes its Pre step, at the same index.
		void Join(FUAFAnimNode& Node);

		// Appends the specified node as the last member. Its listing decision is pending.
		uint32 AddMember(FUAFAnimNode& Node);

		// Returns whether the specified member lists its children one by one, given the External steps of the members
		// that already decided.
		[[nodiscard]] bool ShouldListChildren(uint32 MemberIndex) const;

		// Takes the nodes below the specified member in preorder as members while there is room.
		// The nodes are not visited yet in this update, so the visit order does not change.
		// One rebuild then builds the steps, in place of one rebuild for each node that joins.
		void AbsorbDescendants(uint32 FirstMemberIndex);

		// Builds the steps from the members and the live tree, then packs the AnimOps
		void Rebuild();

		// Packs the cached AnimOps of the members in step order
		void PackAnimOps();

		// Returns the index of the specified step, or INDEX_NONE
		[[nodiscard]] int32 FindStep(EStepKind Kind, uint32 Index) const;

		// Appends the cached AnimOps of the steps that the walk in progress ran and did not append yet.
		// The step that runs now is not included, because UpdateGraph appends its AnimOp after the step.
		// Call it before the cached AnimOps change, so that a change only reaches the steps that did not run.
		void FlushActiveWalk();

		// ---- The data that the traversal reads or writes ----

		// Members that implement PreUpdate or PostUpdate, one bit per member index
		uint16 HasPreUpdateBitset = 0;
		uint16 HasPostUpdateBitset = 0;

		// The current number of members
		uint8 NumNodes = 0;

		uint8 NumSteps = 0;
		uint8 NumExternals = 0;
		uint8 NumAnimOps = 0;

		// The index of the Pre step of the last member. A node can join only at an External step after it, which
		// keeps the members in preorder.
		uint8 LastMemberPreStep = 0;

		// Whether members left the cluster or changed their children since the steps were built
		bool bIsStale = false;

		// Members that list their children one by one with External steps (so the children can join), rather than
		// with one Children step. Decided once when the member joins, and again when its children change.
		// The traversal reads it at each Pre step, so it is in the first cache line.
		uint16 ListsChildrenBitset = 0;

		// The walk in progress over this cluster, or null.
		// The cluster traversal sets it when a walk begins, and clears it when the walk ends or when it abandons the walk.
		// It is in the first cache line, because the traversal writes it at the start and at the end of each walk.
		Private::FClusterWalkState* ActiveWalk = nullptr;

		// The members, in preorder. The entries after NumNodes stay valid while the cluster is stale, because the
		// steps can still refer to them.
		FUAFAnimNode* Nodes[MAX_NODES];

		// The external children, their clusters, the steps and the AnimOps, packed. See the Get functions above.
		alignas(void*) uint8 PackedData[PACKED_DATA_SIZE];

		// ---- The data for changes and formation ----

		// For each member, the index of its packed Pre/PostAnimOp, or INVALID_SLOT
		uint8 PreAnimOpSlots[MAX_NODES];
		uint8 PostAnimOpSlots[MAX_NODES];

		// Members whose ListsChildrenBitset bit is decided at the next rebuild
		uint16 PendingDecisionBitset = 0;

		// The number of times this cluster built its steps, for tests.
		uint32 NumRebuilds = 0;

		friend class FUAFAnimNode;
		friend struct FUAFAnimNodeClusterUpdater;
		friend UE_API void DestroyClusters(FUAFAnimNode& RootNode);
	};
}
#endif

#undef UE_API
