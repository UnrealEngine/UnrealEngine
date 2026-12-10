// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ProcessingTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/ArchetypeTypes.h"
#include "MassSystem.h"
#include "Containers/StaticArray.h"

#define UE_API MASSCORE_API

// Exported so tests can scope-override the dependency solver's intentional error/warning logging
// (see MassEntityLLTFixture.h); mirrors LogMass in MassLogging.h.
UE_API DECLARE_LOG_CATEGORY_EXTERN(LogMassDependencies, Warning, All);

class UMassProcessor;
namespace UE::Mass
{
	struct FTypeManager;
} // namespace UE::Mass

namespace EMassAccessOperation
{
	constexpr uint32 Read = 0;
	constexpr uint32 Write = 1;
	constexpr uint32 MAX = 2;
};

template<typename T>
struct TMassExecutionAccess
{
	T Read;
	T Write;

	T& operator[](const uint32 OpIndex)
	{
		check(OpIndex < EMassAccessOperation::MAX);
		return OpIndex == EMassAccessOperation::Read ? Read : Write;
	}

	const T& operator[](const uint32 OpIndex) const
	{
		check(OpIndex < EMassAccessOperation::MAX);
		return OpIndex == EMassAccessOperation::Read ? Read : Write;
	}

	TConstArrayView<T> AsArrayView() const
	{
		return MakeArrayView(&Read, 2);
	}

	bool IsEmpty() const
	{
		return Read.IsEmpty() && Write.IsEmpty();
	}
};

/**
 * TMassExecutionAccess specialization for FMassConstSharedFragmentBitSet to enforce lack of access (not needed) and
 * no "Write" component (conceptually doesn't make sense).
 */
template<>
struct TMassExecutionAccess<FMassConstSharedFragmentBitSet>
{
	FMassConstSharedFragmentBitSet Read;
	TConstArrayView<FMassConstSharedFragmentBitSet> AsArrayView() const
	{
		return MakeArrayView(&Read, 1);
	}
	bool IsEmpty() const
	{
		return Read.IsEmpty();
	}
};

struct FMassExecutionRequirements
{
	UE_API void Append(const FMassExecutionRequirements& Other);
	UE_API void CountResourcesUsed();
	UE_API int32 GetTotalBitsUsedCount();
	UE_API bool IsEmpty() const;
	UE_API FMassArchetypeCompositionDescriptor AsCompositionDescriptor() const;

	TMassExecutionAccess<FMassFragmentBitSet> Fragments;
	TMassExecutionAccess<FMassFragmentBitSet> IndirectFragments;
	TMassExecutionAccess<FMassChunkFragmentBitSet> ChunkFragments;
	TMassExecutionAccess<FMassSharedFragmentBitSet> SharedFragments;
	TMassExecutionAccess<FMassConstSharedFragmentBitSet> ConstSharedFragments;
	TMassExecutionAccess<FMassSystemBitSet> RequiredSubsystems;
	/** Sparse elements - treated like indirect fragments (archetype-agnostic access) */
	TMassExecutionAccess<FMassElementBitSet> SparseElements;
	FMassTagBitSet RequiredAllTags;
	FMassTagBitSet RequiredAnyTags;
	FMassTagBitSet RequiredNoneTags;
	int32 ResourcesUsedCount = INDEX_NONE;
};

struct FMassProcessorDependencySolver
{
	struct FNode
	{
		FNode(const FName InName, UMassProcessor* InProcessor, const int32 InNodeIndex = INDEX_NONE)
			: Name(InName), Processor(InProcessor), NodeIndex(InNodeIndex)
		{
		}

		bool IsGroup() const
		{
			return Processor == nullptr;
		}
		/**
		 * @return `true` when everything's fine, `false` when cycles have been encountered. If that
		 *	happens `OutCycleIndices` gets filled with the relevant node indices.
		 */
		bool IncreaseWaitingNodesCount(TArrayView<FNode> InAllNodes, const int32 IterationsLimit, TArray<int32>& OutCycleIndices);
		bool IncreaseWaitingNodesCountAndPriority(TArrayView<FNode> InAllNodes, const int32 IterationsLimit, TArray<int32>& OutCycleIndices
			, const int32 InChildPriority = TNumericLimits<int32>::Min());
		void UpdateExecutionPriority(const int32 ChildExecutionPriority)
		{
			// picking the max execution priority - note that we're increasing child
			// priority to ensure dependencies  always have a higher stored priority
			// than the nodes that depend on them
			MaxExecutionPriority = FMath::Max(int32(ChildExecutionPriority) + 1, MaxExecutionPriority);
		}


		FName Name;
		UMassProcessor* Processor = nullptr;
		TArray<int32> OriginalDependencies;
		TArray<int32> TransientDependencies;
		TArray<FName> ExecuteBefore;
		TArray<FName> ExecuteAfter;
		FMassExecutionRequirements Requirements;
		int32 NodeIndex = INDEX_NONE;
		/** indicates how often given node can be found in dependencies sequence for other nodes  */
		int32 TotalWaitingNodes = 0;
		/**
		 * The highest execution priority across this node and all nodes in its logical dependency chain.
		 * Nodes that are only dependencies due to resource contention (i.e. blocking shared resources)
		 * are excluded from this calculation.
		 * Note: we use int32 rather than UMassProcessor.ExecutionPriority's int16 to avoid overflow
		 * when propagating priorities in UpdateExecutionPriority.
		 */
		int32 MaxExecutionPriority = 0;
		/**
		 * indicates how deep within dependencies graph this give node is, or in other words, what's the longest sequence
		 * from this node to a dependency-less "parent" node
		 */
		int32 SequencePositionIndex = 0;
		TArray<int32> SubNodeIndices;
		TArray<FMassArchetypeHandle> ValidArchetypes;
	};

public:
	/** Optionally returned by ResolveDependencies and contains information about processors that have been pruned and
	 *  other potentially useful bits. Callers can cache it across frames - the processing phase manager holds one per
	 *  phase and revalidates it via IsResultUpToDateIncremental. */
	struct FResult
	{
		FString DependencyGraphFileName;
		TArray<TObjectPtr<UMassProcessor>> PrunedProcessors;
		int32 MaxSequenceLength = 0;
		uint32 ArchetypeDataVersion = 0;
		/** value of the entity manager's query-cache full rebuild serial at the time this result was produced */
		uint32 QueryCacheFullRebuildSerial = 0;
		/** number of non-pruned processor nodes in the solved graph - lets IsResultUpToDateIncremental detect
		 *  processor-set changes it cannot otherwise reason about. Comparing counts suffices because the caller's
		 *  processor view (UMassCompositeProcessor's ChildPipeline) gets built by filtering the very processor
		 *  array the solve ran on, and for a subset equal cardinality implies equal membership. Note the subset
		 *  property is a convention, not an enforced invariant - code mutating the pipeline outside the solve flow
		 *  (e.g. UMassCompositeProcessor::SetProcessors) could defeat a pure count comparison. */
		int32 ActiveProcessorCount = 0;

		void Reset()
		{
			PrunedProcessors.Reset();
			MaxSequenceLength = 0;
			ArchetypeDataVersion = 0;
			QueryCacheFullRebuildSerial = 0;
			ActiveProcessorCount = 0;
		}
	};

	UE_API FMassProcessorDependencySolver(TArrayView<UMassProcessor* const> InProcessors, const bool bIsGameRuntime = true);
	UE_API void ResolveDependencies(TArray<FMassProcessorOrderInfo>& OutResult, TSharedPtr<FMassEntityManager> EntityManager = nullptr, FResult* InOutOptionalResult = nullptr);

	UE_API static void CreateSubGroupNames(FName InGroupName, TArray<FString>& SubGroupNames);

	/** Determines whether the dependency solving that produced InResult will produce different results if run with a given EntityManager */
	static UE_API bool IsResultUpToDate(const FResult& InResult, TSharedPtr<FMassEntityManager> EntityManager);

	/**
	 * Incremental alternative to IsResultUpToDate: rather than treating every archetype creation as invalidating,
	 * determines whether the changes since InOutResult was produced can actually affect the solver's output.
	 * Side effects first: on a positive verdict InOutResult.ArchetypeDataVersion gets advanced to the current
	 * version (so subsequent calls can short-circuit on the version comparison), and the function refreshes the
	 * cached archetype data of ActiveProcessors' and pruned processors' owned queries - but only as far as the
	 * verdict requires: nothing gets refreshed when the version is unchanged or the entry checks already fail,
	 * and the refresh stops at the first processor forcing a negative verdict.
	 * The result is declared out of date when the processor set changed, a query's requirements changed (tracked
	 * via FMassEntityManager::GetQueryCacheFullRebuildSerial), a new archetype revives a pruned processor, or
	 * a new archetype introduces the first archetype overlap between a pair of active processors with conflicting
	 * access to archetype-gated element types (see FResourceUsage::HandleElementType for the overlap gating).
	 * It is also conservatively declared out of date whenever the version-based matching cannot be trusted for
	 * some processor - an owned query using an archetype match override, or bound to a different entity manager.
	 * Otherwise the cached result is guaranteed to remain a valid solution for the current archetype set. Note
	 * this is subtly weaker than being identical to what a fresh solve would produce: the solver's scheduling
	 * fine-tuning (FResourceUsage::CanAccessRequirements) consults archetype overlaps of non-conflicting node
	 * pairs as well, so a fresh solve could pick a different, equally valid node ordering.
	 * @param ActiveProcessors the processor set InOutResult was solved for, minus the pruned processors (the
	 *	processing phase manager passes the phase's child processor view); a set mismatch invalidates the result
	 * @return true when InOutResult remains a valid solution for EntityManager's current state, false when the
	 *	graph needs to be re-solved
	 */
	static UE_API bool IsResultUpToDateIncremental(FResult& InOutResult, TConstArrayView<UMassProcessor*> ActiveProcessors, const TSharedRef<FMassEntityManager>& EntityManager);

	bool IsSolvingForSingleThread() const
	{
		return bSingleThreadTarget;
	}

protected:
	// note that internals are protected rather than private to support unit testing

	struct FResourceUsage
	{
		// note that the constructor and SubmitNode are exported so that tests living in other modules can
		// replay resource submission in an explicitly chosen node order, rather than depending on the order
		// PerformSolverStep's pick heuristics happen to produce.
		// InAllNodes is aliased rather than copied, and the archetype rows every submission tests against are
		// interned from the nodes' ValidArchetypes here, at construction. The array therefore has to outlive
		// this instance, must not be resized, and its nodes' ValidArchetypes must not change in the meantime.
		// SubmitNode detects a resize, and (under DO_CHECK) divergence between the submitted node's
		// ValidArchetypes and its interned row - already-submitted nodes are not re-checked, and the array's
		// destruction is never detected.
		UE_API FResourceUsage(const TArray<FNode>& InAllNodes);

		bool CanAccessRequirements(int32 NodeIndex) const;
		UE_API void SubmitNode(const int32 NodeIndex, FNode& InOutNode);

	private:
		struct FResourceUsers
		{
			TArray<int32> Users;
		};

		struct FResourceAccess
		{
			TArray<FResourceUsers> Access;
		};

		FMassExecutionRequirements Requirements;
		TMassExecutionAccess<FResourceAccess> FragmentsAccess;
		TMassExecutionAccess<FResourceAccess> IndirectFragmentsAccess;
		TMassExecutionAccess<FResourceAccess> ChunkFragmentsAccess;
		TMassExecutionAccess<FResourceAccess> SharedFragmentsAccess;
		TMassExecutionAccess<FResourceAccess> RequiredSubsystemsAccess;
		TMassExecutionAccess<FResourceAccess> SparseElementsAccess;
		TConstArrayView<FNode> AllNodesView;
		/** The array AllNodesView was made from, kept so that SubmitNode can tell whether the view still matches it */
		const TArray<FNode>* AllNodesSource = nullptr;

		template<typename TBitSet>
		void HandleElementType(TMassExecutionAccess<FResourceAccess>& ElementAccess
			, const TMassExecutionAccess<TBitSet>& TestedRequirements, FMassProcessorDependencySolver::FNode& InOutNode, const int32 NodeIndex, bool bSkipArchetypeOverlapTest = false);

		template<typename TBitSet>
		static bool CanAccess(const TMassExecutionAccess<TBitSet>& StoredElements, const TMassExecutionAccess<TBitSet>& TestedElements);

		/** Determines whether any of the Elements' (i.e. Fragment, Tag,...) users operate on any of the archetypes valid for the node at NodeIndex. */
		bool HasArchetypeConflict(const TMassExecutionAccess<FResourceAccess>& ElementAccess, int32 NodeIndex) const;

		/**
		 * @param NodeIndexA index of one node; must be below the node count captured at construction (checked via GetNodeRow).
		 * @param NodeIndexB index of the other node, same range.
		 * @return whether the two nodes' interned archetype rows share at least one archetype.
		 */
		bool DoNodeArchetypesOverlap(int32 NodeIndexA, int32 NodeIndexB) const;

		/**
		 * @param SuperNodeIndex index of the node whose interned row is tested as the superset; must be below the node count captured at construction.
		 * @param SubNodeIndex index of the node whose interned row is tested as the subset, same range.
		 * @return whether SuperNodeIndex's row contains every archetype of SubNodeIndex's.
		 */
		bool DoesNodeCoverArchetypes(int32 SuperNodeIndex, int32 SubNodeIndex) const;

		/** @return the node's interned archetype row, bounds-checked under DO_CHECK. */
		const uint64* GetNodeRow(int32 NodeIndex) const;

		/** Word range [FirstWord, LastWord] holding a node's set bits; FirstWord > LastWord means an empty row. */
		struct FRowSpan
		{
			int32 FirstWord = TNumericLimits<int32>::Max();
			int32 LastWord = INDEX_NONE;
		};

		/**
		 * Per-node archetype membership, one ArchetypeWordsPerNode-word row per node, over archetype indices
		 * interned at construction from the nodes' ValidArchetypes. Rows never change after construction.
		 */
		TArray<uint64> NodeArchetypeBits;
		/** Index-aligned with the rows; lets the predicates skip words outside either node's set-bit range. */
		TArray<FRowSpan> NodeRowSpans;
		int32 ArchetypeWordsPerNode = 0;

#if DO_CHECK
		/** The construction-time interning, kept so SubmitNode can verify a node's ValidArchetypes still match its row. */
		TMap<FMassArchetypeHandle, int32> DebugArchetypeIndexMap;
#endif // DO_CHECK
	};

	/**
	 * Traverses InOutIndicesRemaining in search of the first RootNode's node that has no dependencies left. Once found
	 * the node's index gets added to OutNodeIndices, removed from dependency lists from all other nodes and the function
	 * quits.
	 * @return 'true' if a dependency-less node has been found and added to OutNodeIndices; 'false' otherwise.
	 */
	bool PerformSolverStep(FResourceUsage& ResourceUsage, TArray<int32>& InOutIndicesRemaining, TArray<int32>& OutNodeIndices);

	int32 CreateNodes(UMassProcessor& Processor);
	void BuildDependencies();
	void Solve(TArray<FMassProcessorOrderInfo>& OutResult);
	void LogNode(const FNode& Node, int Indent = 0);

	/** Finds out which subsystems handle multithreaded RW operations, and caches the result in MultiThreadedSystemsBitSet */
	void GatherSubsystemInformation(const UE::Mass::FTypeManager& TypeManager);

	TArrayView<UMassProcessor* const> Processors;

	/**
	 * indicates whether we're generating processor order to be run in single-threaded or multithreaded environment (usually
	 * this means Dedicated Server vs Any other configuration). In Single-Threaded mode we can skip a bunch of expensive,
	 * fine-tuning tests.
	 * @Note currently the value depends on MASS_DO_PARALLEL and there's no way to configure it otherwise, but there's
	 * nothing inherently stopping us from letting users configure it.
	 */
	const bool bSingleThreadTarget = !MASS_DO_PARALLEL;
	const bool bGameRuntime = true;
	FString DependencyGraphFileName;
	TArray<FNode> AllNodes;
	TMap<FName, int32> NodeIndexMap;

	/** Stores the subsystems we know of that handle multithreaded access well - we filter those out, we don't need to consider them. */
	FMassSystemBitSet MultiThreadedSystemsBitSet;
};

#undef UE_API
