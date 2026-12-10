// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ProcessorDependencySolver.h"
#include "Mass/EntityLinkFragments.h"
#include "Mass/TypeManager.h"
#include "Algo/Count.h"
#include "Algo/Reverse.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Math/RandomStream.h"
#include "Misc/Optional.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT::DependencySolverProperty
{
namespace
{

//-----------------------------------------------------------------------------
// Scoped overrides
//-----------------------------------------------------------------------------
/** Forces a boolean console variable for the scope and restores the previous value. */
struct FScopedBoolCVar
{
	FScopedBoolCVar(const TCHAR* Name, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
	{
		// a renamed variable would leave the solve running against the ambient setting, and the destructor dereferences Variable
		INFO("The overridden console variable exists");
		REQUIRE(Variable != nullptr);
		bPrevious = Variable->GetBool();
		Variable->Set(bValue, ECVF_SetByCode);
		// a higher-priority setter (e.g. the command line) silently wins over SetByCode
		INFO("The overridden console variable takes the forced value");
		CHECK(Variable->GetBool() == bValue);
	}

	~FScopedBoolCVar()
	{
		Variable->Set(bPrevious, ECVF_SetByCode);
	}

	IConsoleVariable* Variable = nullptr;
	bool bPrevious = false;
};

/** Silences the Errors and Warnings the solver logs when it finds and cuts a dependency cycle. */
#if !NO_LOGGING
struct FExpectCycleErrors { FLogScopedVerbosityOverride Override{ &LogMassDependencies, ELogVerbosity::Fatal }; };
#else
struct FExpectCycleErrors { FExpectCycleErrors() {} };
#endif // !NO_LOGGING

#if !NO_LOGGING
/**
 * Counts the Errors LogMassDependencies logs while in scope.
 * The verdict of a low-level test comes from the Catch2 report and the exit code, not from the log.
 */
struct FDependencyErrorCounter : FOutputDevice
{
	FDependencyErrorCounter()
	{
		// drains lines an earlier case left queued, which the flush in GetNumErrors would otherwise deliver here
		GLog->FlushThreadedLogs();
		GLog->AddOutputDevice(this);
	}

	virtual ~FDependencyErrorCounter() override
	{
		GLog->RemoveOutputDevice(this);
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		const bool bIsError = (Verbosity & ELogVerbosity::VerbosityMask) <= ELogVerbosity::Error;
		NumErrors += (bIsError && Category == LogMassDependencies.GetCategoryName()) ? 1 : 0;
	}

	int32 GetNumErrors()
	{
		GLog->FlushThreadedLogs();
		return NumErrors;
	}

private:
	int32 NumErrors = 0;
};
#endif // !NO_LOGGING

//-----------------------------------------------------------------------------
// Solver access and per-processor facts
//-----------------------------------------------------------------------------
/** Exposes the archetypes each node matched, which the solver only keeps in protected state. */
struct FInspectableSolver : FMassProcessorDependencySolver
{
	using FMassProcessorDependencySolver::FMassProcessorDependencySolver;

	/**
	 * @param NodeName			Name of the node to look up.
	 * @param OutArchetypes		Receives the distinct archetypes the node matched.
	 *						FNode::ValidArchetypes can hold a handle more than once.
	 * @return false when the solver holds no node of that name, in which case OutArchetypes is left untouched.
	 */
	bool GetMatchedArchetypes(const FName NodeName, TSet<FMassArchetypeHandle>& OutArchetypes) const
	{
		const int32* NodeIndex = NodeIndexMap.Find(NodeName);
		if (NodeIndex == nullptr)
		{
			return false;
		}
		OutArchetypes.Reset();
		OutArchetypes.Append(AllNodes[*NodeIndex].ValidArchetypes);
		return true;
	}

	/**
	 * Rebuilds the numbering the solver gives archetypes when it interns them into per-node bit rows:
	 * the order of first appearance, walking the nodes in order and each node's ValidArchetypes in order.
	 * @param OutArchetypeIndices	Receives the bit index of every archetype a node matched.
	 */
	void GetArchetypeIndices(TMap<FMassArchetypeHandle, int32>& OutArchetypeIndices) const
	{
		OutArchetypeIndices.Reset();
		for (const FNode& Node : AllNodes)
		{
			for (const FMassArchetypeHandle& Archetype : Node.ValidArchetypes)
			{
				const int32 NextIndex = OutArchetypeIndices.Num();
				OutArchetypeIndices.FindOrAdd(Archetype, NextIndex);
			}
		}
	}
};

/** What the property checks know about one processor handed to the solver. */
struct FProcessorFacts
{
	FName Name;
	UMassProcessor* Processor = nullptr;
	/** The processor's exported requirements, less the subsystems declared safe for concurrent writes. */
	FMassExecutionRequirements Requirements;
	/** The archetypes the solver matched for the processor's node. */
	TSet<FMassArchetypeHandle> Archetypes;
	/**
	 * The archetypes the processor's owned queries match, asked of the processor again after the solve.
	 * The solver fills its nodes through the same UMassProcessor::GetArchetypesMatchingOwnedQueries,
	 * so a difference shows the solver mishandling what it gathered, not a fault in the matching itself.
	 */
	TSet<FMassArchetypeHandle> QueryArchetypes;
	/** A pruned processor does not run, so it is expected to be absent from the result and to carry no ordering obligation. */
	bool bPruned = false;
};

/** @return the name the solver files the processor under, see FMassProcessorDependencySolver::CreateNodes */
FName GetNodeName(const UMassProcessor& Processor)
{
	return Processor.ShouldAllowMultipleInstances() ? Processor.GetFName() : Processor.GetClass()->GetFName();
}

//-----------------------------------------------------------------------------
// Property checks
//-----------------------------------------------------------------------------
/** @return true when the two access sets name a common element that at least one side writes */
template<typename TBitSet>
bool HasWriteConflict(const TMassExecutionAccess<TBitSet>& AccessA, const TMassExecutionAccess<TBitSet>& AccessB)
{
	return AccessA.Write.HasAny(AccessB.Write) || AccessA.Write.HasAny(AccessB.Read) || AccessB.Write.HasAny(AccessA.Read);
}

/**
 * The ordering contract between two processors, stated on their exported requirements alone.
 * Direct and chunk fragment access is confined to the archetypes a processor matches, so it conflicts only on a common archetype.
 * Mutable shared fragment access is held to the same rule because that is the solver's policy (see ArchetypeGatedElementAccess),
 * not because it is confined: one shared value can be referenced from several archetypes, and this predicate does not order its writers across them.
 * Indirect fragment, subsystem and sparse element access reaches past those archetypes, so it conflicts regardless.
 * Indirect and direct fragment access name the same fragments, so they conflict with each other as well.
 * Const shared fragments and tags are never written, so they never conflict.
 * @param RequirementsA			One processor's requirements, less the subsystems declared safe for concurrent writes.
 * @param RequirementsB			The other processor's requirements, likewise.
 * @param bArchetypesOverlap	Whether the two processors match at least one common archetype.
 * @return true when one of the two processors has to wait for the other.
 */
bool NeedsOrder(const FMassExecutionRequirements& RequirementsA, const FMassExecutionRequirements& RequirementsB, const bool bArchetypesOverlap)
{
	if (bArchetypesOverlap
		&& (HasWriteConflict(RequirementsA.Fragments, RequirementsB.Fragments)
			|| HasWriteConflict(RequirementsA.ChunkFragments, RequirementsB.ChunkFragments)
			|| HasWriteConflict(RequirementsA.SharedFragments, RequirementsB.SharedFragments)))
	{
		return true;
	}

	return HasWriteConflict(RequirementsA.IndirectFragments, RequirementsB.IndirectFragments)
		|| HasWriteConflict(RequirementsA.IndirectFragments, RequirementsB.Fragments)
		|| HasWriteConflict(RequirementsA.Fragments, RequirementsB.IndirectFragments)
		|| HasWriteConflict(RequirementsA.RequiredSubsystems, RequirementsB.RequiredSubsystems)
		|| HasWriteConflict(RequirementsA.SparseElements, RequirementsB.SparseElements);
}

bool DoArchetypesOverlap(const TSet<FMassArchetypeHandle>& ArchetypesA, const TSet<FMassArchetypeHandle>& ArchetypesB)
{
	for (const FMassArchetypeHandle& Archetype : ArchetypesA)
	{
		if (ArchetypesB.Contains(Archetype))
		{
			return true;
		}
	}
	return false;
}

/**
 * @param ArchetypeIndices	The bit index the solver gives each archetype.
 * @return whether the sets have a common archetype and every common one sits past the first 64-bit word of the solver's rows.
 */
bool DoArchetypesOverlapPastFirstWordOnly(const TSet<FMassArchetypeHandle>& ArchetypesA, const TSet<FMassArchetypeHandle>& ArchetypesB
	, const TMap<FMassArchetypeHandle, int32>& ArchetypeIndices)
{
	bool bHasCommonArchetype = false;
	for (const FMassArchetypeHandle& Archetype : ArchetypesA)
	{
		if (ArchetypesB.Contains(Archetype))
		{
			if (ArchetypeIndices.FindChecked(Archetype) < 64)
			{
				return false;
			}
			bHasCommonArchetype = true;
		}
	}
	return bHasCommonArchetype;
}

/**
 * A processor's task gets the completion of its Dependencies as prerequisites, so From waits for To exactly when such a path exists.
 * A name no entry carries leads nowhere, which keeps the query meaningful on a malformed result.
 * @return true when the entry named From reaches the entry named To over one or more dependency edges.
 */
bool HasDependencyPath(TConstArrayView<FMassProcessorOrderInfo> Result, const FName From, const FName To)
{
	TArray<FName> Pending({ From });
	TSet<FName> Visited;
	while (Pending.Num())
	{
		const FName Name = Pending.Pop(EAllowShrinking::No);
		if (Visited.Contains(Name))
		{
			continue;
		}
		Visited.Add(Name);

		const FMassProcessorOrderInfo* Entry = Result.FindByPredicate([Name](const FMassProcessorOrderInfo& Candidate)
			{
				return Candidate.Name == Name;
			});
		if (Entry != nullptr)
		{
			if (Entry->Dependencies.Contains(To))
			{
				return true;
			}
			Pending.Append(Entry->Dependencies);
		}
	}
	return false;
}

bool AreOrdered(TConstArrayView<FMassProcessorOrderInfo> Result, const FName NameA, const FName NameB)
{
	return HasDependencyPath(Result, NameA, NameB) || HasDependencyPath(Result, NameB, NameA);
}

/**
 * The result holds every non-pruned processor exactly once and nothing else, and every dependency names an earlier entry of a lower SequenceIndex.
 * UMassCompositeProcessor::BuildFlatProcessingGraph maps each name to one entry and resolves dependency names against the entries already walked,
 * so it relies on names being unique and on dependencies naming earlier entries.
 * @param OutViolations		Receives one line per violation found.
 */
void CheckWellFormed(TConstArrayView<FProcessorFacts> Facts, TConstArrayView<FMassProcessorOrderInfo> Result, TArray<FString>& OutViolations)
{
	for (int32 EntryIndex = 0; EntryIndex < Result.Num(); ++EntryIndex)
	{
		const FMassProcessorOrderInfo& Entry = Result[EntryIndex];
		const FString EntryName = Entry.Name.ToString();

		const FProcessorFacts* EntryFacts = Facts.FindByPredicate([&Entry](const FProcessorFacts& Candidate)
			{
				return Candidate.Name == Entry.Name;
			});
		if (EntryFacts == nullptr)
		{
			OutViolations.Add(FString::Printf(TEXT("well-formedness: %s is emitted but names no input processor"), *EntryName));
		}
		else if (EntryFacts->bPruned)
		{
			OutViolations.Add(FString::Printf(TEXT("well-formedness: %s is emitted although it is pruned"), *EntryName));
		}
		else if (EntryFacts->Processor != Entry.Processor)
		{
			OutViolations.Add(FString::Printf(TEXT("well-formedness: %s is emitted with a processor other than the one of that name"), *EntryName));
		}

		if (Entry.NodeType != FMassProcessorOrderInfo::EDependencyNodeType::Processor)
		{
			OutViolations.Add(FString::Printf(TEXT("well-formedness: %s is not emitted as a processor node"), *EntryName));
		}

		TArray<FName> SeenDependencies;
		for (const FName Dependency : Entry.Dependencies)
		{
			if (SeenDependencies.Contains(Dependency))
			{
				OutViolations.Add(FString::Printf(TEXT("well-formedness: %s lists dependency %s twice"), *EntryName, *Dependency.ToString()));
				continue;
			}
			SeenDependencies.Add(Dependency);

			const int32 DependencyIndex = Result.Left(EntryIndex).IndexOfByPredicate([Dependency](const FMassProcessorOrderInfo& Candidate)
				{
					return Candidate.Name == Dependency;
				});
			if (DependencyIndex == INDEX_NONE)
			{
				OutViolations.Add(FString::Printf(TEXT("well-formedness: %s depends on %s, which is not an earlier entry")
					, *EntryName, *Dependency.ToString()));
			}
			else if (Result[DependencyIndex].SequenceIndex >= Entry.SequenceIndex)
			{
				OutViolations.Add(FString::Printf(TEXT("well-formedness: %s has sequence index %d, not above that of its dependency %s (%d)")
					, *EntryName, Entry.SequenceIndex, *Dependency.ToString(), Result[DependencyIndex].SequenceIndex));
			}
		}
	}

	for (const FProcessorFacts& ProcessorFacts : Facts)
	{
		if (ProcessorFacts.bPruned == false)
		{
			const int32 NumEmitted = static_cast<int32>(Algo::CountIf(Result, [&ProcessorFacts](const FMassProcessorOrderInfo& Candidate)
				{
					return Candidate.Name == ProcessorFacts.Name;
				}));
			if (NumEmitted != 1)
			{
				OutViolations.Add(FString::Printf(TEXT("well-formedness: %s is expected exactly once, emitted %d times")
					, *ProcessorFacts.Name.ToString(), NumEmitted));
			}
		}
	}
}

/**
 * Every two non-pruned processors that NeedsOrder are connected by a dependency path, one way or the other.
 * @param OutViolations		Receives one line per conflicting pair left unordered.
 * @return the number of conflicting pairs, i.e. of obligations evaluated.
 */
int32 CheckConflictsOrdered(TConstArrayView<FProcessorFacts> Facts, TConstArrayView<FMassProcessorOrderInfo> Result, TArray<FString>& OutViolations)
{
	int32 NumObligations = 0;
	for (int32 IndexA = 0; IndexA < Facts.Num(); ++IndexA)
	{
		for (int32 IndexB = IndexA + 1; IndexB < Facts.Num(); ++IndexB)
		{
			const FProcessorFacts& FactsA = Facts[IndexA];
			const FProcessorFacts& FactsB = Facts[IndexB];
			if (FactsA.bPruned || FactsB.bPruned
				|| NeedsOrder(FactsA.Requirements, FactsB.Requirements, DoArchetypesOverlap(FactsA.Archetypes, FactsB.Archetypes)) == false)
			{
				continue;
			}

			++NumObligations;
			if (AreOrdered(Result, FactsA.Name, FactsB.Name) == false)
			{
				OutViolations.Add(FString::Printf(TEXT("conflict: %s and %s have conflicting access but neither waits for the other")
					, *FactsA.Name.ToString(), *FactsB.Name.ToString()));
			}
		}
	}
	return NumObligations;
}

/**
 * Reads the declared order off the processors' execution order settings, without consulting the solver.
 * A name in ExecuteBefore or ExecuteAfter stands for the non-pruned processor of that name,
 * or for every non-pruned processor whose ExecuteInGroup is that group or one nested in it, or for nothing.
 * Only non-pruned processors declare anything.
 * @param OutPairs	Receives (first, second) indices into Facts, each meaning the second processor has to wait for the first.
 */
void GatherDeclaredOrder(TConstArrayView<FProcessorFacts> Facts, TArray<TPair<int32, int32>>& OutPairs)
{
	auto GatherDenoted = [Facts](const FName Name, TArray<int32>& OutDenoted)
	{
		OutDenoted.Reset();
		if (Name.IsNone())
		{
			return;
		}

		const int32 NamedProcessorIndex = Facts.IndexOfByPredicate([Name](const FProcessorFacts& Candidate)
			{
				return Candidate.Name == Name;
			});
		if (NamedProcessorIndex != INDEX_NONE)
		{
			if (Facts[NamedProcessorIndex].bPruned == false)
			{
				OutDenoted.Add(NamedProcessorIndex);
			}
			return;
		}

		const FString NestedGroupPrefix = Name.ToString() + TEXT(".");
		for (int32 FactsIndex = 0; FactsIndex < Facts.Num(); ++FactsIndex)
		{
			const FName Group = Facts[FactsIndex].Processor->GetExecutionOrder().ExecuteInGroup;
			if (Facts[FactsIndex].bPruned == false
				&& (Group == Name || Group.ToString().StartsWith(NestedGroupPrefix, ESearchCase::IgnoreCase)))
			{
				OutDenoted.Add(FactsIndex);
			}
		}
	};

	OutPairs.Reset();
	TArray<int32> Denoted;
	for (int32 FactsIndex = 0; FactsIndex < Facts.Num(); ++FactsIndex)
	{
		if (Facts[FactsIndex].bPruned)
		{
			continue;
		}

		const FMassProcessorExecutionOrder& ExecutionOrder = Facts[FactsIndex].Processor->GetExecutionOrder();
		for (const FName Name : ExecutionOrder.ExecuteAfter)
		{
			GatherDenoted(Name, Denoted);
			for (const int32 FirstIndex : Denoted)
			{
				OutPairs.AddUnique({ FirstIndex, FactsIndex });
			}
		}
		for (const FName Name : ExecutionOrder.ExecuteBefore)
		{
			GatherDenoted(Name, Denoted);
			for (const int32 SecondIndex : Denoted)
			{
				OutPairs.AddUnique({ FactsIndex, SecondIndex });
			}
		}
	}
}

/**
 * A pair naming one node twice is a cycle.
 * @return true when no chain of Pairs leads from a node back to itself
 */
bool IsAcyclic(const int32 NumNodes, TConstArrayView<TPair<int32, int32>> Pairs)
{
	TArray<int32> NumPredecessors;
	NumPredecessors.SetNumZeroed(NumNodes);
	for (const TPair<int32, int32>& Pair : Pairs)
	{
		++NumPredecessors[Pair.Value];
	}

	TArray<int32> Ready;
	for (int32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
	{
		if (NumPredecessors[NodeIndex] == 0)
		{
			Ready.Add(NodeIndex);
		}
	}

	int32 NumOrdered = 0;
	while (Ready.Num())
	{
		const int32 NodeIndex = Ready.Pop(EAllowShrinking::No);
		++NumOrdered;
		for (const TPair<int32, int32>& Pair : Pairs)
		{
			if (Pair.Key == NodeIndex && --NumPredecessors[Pair.Value] == 0)
			{
				Ready.Add(Pair.Value);
			}
		}
	}
	return NumOrdered == NumNodes;
}

/**
 * Every declared (first, second) pair has a dependency path from second to first, provided the declared order is acyclic.
 * A cyclic declaration cannot be honored in full, so it carries no obligation.
 * @param OutViolations		Receives one line per declared pair without a path.
 * @return the number of declared pairs checked, zero when the declared order is cyclic.
 */
int32 CheckDeclaredOrderKept(TConstArrayView<FProcessorFacts> Facts, TConstArrayView<FMassProcessorOrderInfo> Result, TArray<FString>& OutViolations)
{
	TArray<TPair<int32, int32>> Pairs;
	GatherDeclaredOrder(Facts, Pairs);
	if (IsAcyclic(Facts.Num(), Pairs) == false)
	{
		return 0;
	}

	for (const TPair<int32, int32>& Pair : Pairs)
	{
		const FName First = Facts[Pair.Key].Name;
		const FName Second = Facts[Pair.Value].Name;
		if (HasDependencyPath(Result, Second, First) == false)
		{
			OutViolations.Add(FString::Printf(TEXT("declared order: %s is declared to run before %s, but %s does not wait for it")
				, *First.ToString(), *Second.ToString(), *Second.ToString()));
		}
	}
	return Pairs.Num();
}

//-----------------------------------------------------------------------------
// Fixtures
//-----------------------------------------------------------------------------
/** The processors handed to one solve, the solve's output, and the facts the property checks read. */
struct FSolverPropertyFixture : FMassLLTFixture
{
	TArray<UMassProcessor*> Processors;
	TArray<FMassProcessorOrderInfo> Result;
	FMassProcessorDependencySolver::FResult SolveResult;
	TArray<FProcessorFacts> Facts;
	/** The bit index the solver gave each matched archetype in the last solve. */
	TMap<FMassArchetypeHandle, int32> SolverArchetypeIndices;
	/** Subsystems the test headers declare safe for concurrent writes, which exempts them from ordering. */
	FMassSystemBitSet ThreadSafeSystems;

	FSolverPropertyFixture()
	{
		EntityManager->GetTypeManager().RegisterType<FTestSharedFragment_Int>();
		EntityManager->GetTypeManager().RegisterType<FTestSharedFragment_Float>();
		EntityManager->GetTypeManager().RegisterType<UMassLLTWorldSubsystem>();
		EntityManager->GetTypeManager().RegisterType<UMassLLTParallelSubsystem>();

		ThreadSafeSystems.Add<FMassSystem_LLTParallelSubsystem>();
	}

	template<typename TProcessor>
	TProcessor* AddProcessor()
	{
		TProcessor* Processor = NewTestProcessor<TProcessor>(EntityManager);
		Processors.Add(Processor);
		return Processor;
	}

	/**
	 * Adds the one test processor class that allows query-based pruning, so it is pruned whenever its query matches no archetype.
	 * Its execution order is not reachable from a test, so it never declares any, and its node carries the class name.
	 */
	UMassLLTProcessorAutoExecuteQuery* AddPrunableProcessor()
	{
		UMassLLTProcessorAutoExecuteQuery* Processor = NewObject<UMassLLTProcessorAutoExecuteQuery>();
		// CallInitialize is skipped on purpose: without an auto-execute query UMassProcessor::ConfigureQueries warns about the registered query
		// a solve still needs the query bound to the entity manager
		// deferred subsystem requirements and entity creation requirements stay unresolved, and no test here gives this processor either
		Processor->EntityQuery.Initialize(EntityManager.ToSharedRef());
		Processors.Add(Processor);
		return Processor;
	}

	void Solve(const bool bExpectCycleErrors = false)
	{
		Result.Reset();
		SolveResult.Reset();
		Facts.Reset();

		FInspectableSolver Solver(Processors);
		{
			TOptional<FExpectCycleErrors> ExpectedCycleErrors;
			if (bExpectCycleErrors)
			{
				ExpectedCycleErrors.Emplace();
			}
#if !NO_LOGGING
			TOptional<FDependencyErrorCounter> UnexpectedErrors;
			if (bExpectCycleErrors == false)
			{
				UnexpectedErrors.Emplace();
			}
#endif // !NO_LOGGING
			Solver.ResolveDependencies(Result, EntityManager, &SolveResult);
			Solver.GetArchetypeIndices(SolverArchetypeIndices);
#if !NO_LOGGING
			if (UnexpectedErrors.IsSet())
			{
				INFO("The solver is expected to log no Error for a declaration without a cycle");
				CHECK(UnexpectedErrors->GetNumErrors() == 0);
			}
#endif // !NO_LOGGING
		}

		for (UMassProcessor* Processor : Processors)
		{
			FProcessorFacts& ProcessorFacts = Facts.AddDefaulted_GetRef();
			ProcessorFacts.Name = GetNodeName(*Processor);
			ProcessorFacts.Processor = Processor;
			Processor->ExportRequirements(ProcessorFacts.Requirements);
			ProcessorFacts.Requirements.RequiredSubsystems.Read -= ThreadSafeSystems;
			ProcessorFacts.Requirements.RequiredSubsystems.Write -= ThreadSafeSystems;

			const bool bHasNode = Solver.GetMatchedArchetypes(ProcessorFacts.Name, ProcessorFacts.Archetypes);
			INFO("Every processor handed to the solver is expected to have a node of its name");
			CHECK(bHasNode);

			TArray<FMassArchetypeHandle> QueryArchetypes;
			Processor->GetArchetypesMatchingOwnedQueries(*EntityManager, QueryArchetypes);
			ProcessorFacts.QueryArchetypes.Append(QueryArchetypes);

			ProcessorFacts.bPruned = Processor->ShouldAllowQueryBasedPruning() && ProcessorFacts.Archetypes.IsEmpty();
		}
	}
};

/** Deterministic draws for the generator. */
struct FSeededRandom
{
	explicit FSeededRandom(const int32 Seed)
		: Stream(Seed)
	{
	}

	/** @return a value in [0, Num), scaled from the whole draw since the low bits of the stream's state cycle with a short period */
	int32 Below(const int32 Num)
	{
		return static_cast<int32>((static_cast<uint64>(Stream.GetUnsignedInt()) * static_cast<uint64>(Num)) >> 32);
	}

	bool Chance(const int32 Percent)
	{
		return Below(100) < Percent;
	}

	FRandomStream Stream;
};

const TCHAR* ToText(const EMassFragmentAccess Access)
{
	return Access == EMassFragmentAccess::ReadWrite ? TEXT("RW") : TEXT("R");
}

const TCHAR* ToText(const EMassFragmentPresence Presence)
{
	switch (Presence)
	{
	case EMassFragmentPresence::All:
		return TEXT("All");
	case EMassFragmentPresence::Optional:
		return TEXT("Optional");
	case EMassFragmentPresence::None:
		return TEXT("None");
	default:
		return TEXT("?");
	}
}

/**
 * A processor configuration drawn from a seed: processors with random access, groups, priorities and declared order,
 * plus a random family of archetypes for their queries to match.
 * The generator keeps to the inputs the property checks are stated for.
 * No processor is declared to run before or after itself, directly or through a group it belongs to:
 * FNode::IncreaseWaitingNodesCount and FNode::IncreaseWaitingNodesCountAndPriority assert on a node that depends on itself where DO_CHECK is enabled.
 * Every name in ExecuteBefore or ExecuteAfter stands for at least one non-pruned processor:
 * order declared through any other name is not relayed, see Mass::Dependency::Property::OrderNotRelayedThroughAbsentNode.
 */
struct FGeneratedConfiguration : FSolverPropertyFixture
{
	static constexpr int32 MaxOrderableProcessors = 10;

	int32 Seed = 0;
	bool bPriorityEnabled = true;
	bool bPickHigherPriority = true;
	bool bDeclaredOrderIsCyclic = false;
	/** The processors that can declare order and be named by others, i.e. all but the prunable one. */
	TArray<UMassLLTProcessorBase*> OrderableProcessors;
	TArray<FString> ProcessorDescriptions;
	TArray<FString> ArchetypeDescriptions;

	explicit FGeneratedConfiguration(const int32 InSeed)
		: Seed(InSeed)
	{
		FSeededRandom Random(Seed);

		bPriorityEnabled = Random.Chance(75);
		bPickHigherPriority = Random.Chance(50);
		const bool bAllowCycles = Random.Chance(20);

		GenerateProcessors(Random);
		GenerateArchetypes(Random);
		GenerateDeclaredOrder(Random, bAllowCycles);
	}

	void SolveUnderGeneratedSettings()
	{
		const FScopedBoolCVar PriorityEnabled(TEXT("mass.dependencies.ProcessorExecutionPriorityEnabled"), bPriorityEnabled);
		const FScopedBoolCVar PickHigherPriority(TEXT("mass.dependencies.PickHigherPriorityNodesRegardlessOfRequirements"), bPickHigherPriority);
		// the solver's cycle reports are silenced only when the test itself found a cycle in what it declared
		// a report on an acyclic declaration is counted by Solve and fails the case, unless NO_LOGGING compiles the log out
		INFO(*FString::Printf(TEXT("seed %d"), Seed));
		Solve(/*bExpectCycleErrors=*/bDeclaredOrderIsCyclic);
	}

	FString Describe() const
	{
		FString Description = FString::Printf(
			TEXT("seed %d, ProcessorExecutionPriorityEnabled=%d, PickHigherPriorityNodesRegardlessOfRequirements=%d\n")
			, Seed, bPriorityEnabled ? 1 : 0, bPickHigherPriority ? 1 : 0);
		for (int32 ProcessorIndex = 0; ProcessorIndex < Processors.Num(); ++ProcessorIndex)
		{
			const UMassProcessor& Processor = *Processors[ProcessorIndex];
			const FMassProcessorExecutionOrder& ExecutionOrder = Processor.GetExecutionOrder();
			Description += FString::Printf(TEXT("  %s: priority %d, group %s, before [%s], after [%s], access%s\n")
				, *GetNodeName(Processor).ToString()
				, static_cast<int32>(Processor.GetExecutionPriority())
				, *ExecutionOrder.ExecuteInGroup.ToString()
				, *FString::JoinBy(ExecutionOrder.ExecuteBefore, TEXT(", "), [](const FName Name) { return Name.ToString(); })
				, *FString::JoinBy(ExecutionOrder.ExecuteAfter, TEXT(", "), [](const FName Name) { return Name.ToString(); })
				, *ProcessorDescriptions[ProcessorIndex]);
		}
		for (const FString& ArchetypeDescription : ArchetypeDescriptions)
		{
			Description += FString::Printf(TEXT("  archetype {%s }\n"), *ArchetypeDescription);
		}
		return Description;
	}

private:
	static TConstArrayView<const UScriptStruct*> GetDirectTypes()
	{
		static const UScriptStruct* Types[] = { FTestFragment_Int::StaticStruct(), FTestFragment_Float::StaticStruct()
			, FTestFragment_Bool::StaticStruct(), FTestFragment_Large::StaticStruct() };
		return Types;
	}

	static TConstArrayView<const UScriptStruct*> GetChunkTypes()
	{
		static const UScriptStruct* Types[] = { FTestChunkFragment_Int::StaticStruct(), FTestChunkFragment_Float::StaticStruct() };
		return Types;
	}

	static TConstArrayView<const UScriptStruct*> GetSharedTypes()
	{
		static const UScriptStruct* Types[] = { FTestSharedFragment_Int::StaticStruct(), FTestSharedFragment_Float::StaticStruct() };
		return Types;
	}

	static TConstArrayView<const UScriptStruct*> GetConstSharedTypes()
	{
		static const UScriptStruct* Types[] = { FTestConstSharedFragment_Int::StaticStruct(), FTestConstSharedFragment_Float::StaticStruct() };
		return Types;
	}

	static TConstArrayView<const UScriptStruct*> GetTagTypes()
	{
		static const UScriptStruct* Types[] = { FTestTag_A::StaticStruct(), FTestTag_B::StaticStruct() };
		return Types;
	}

	/** The const shared fragment a linked entity requirement makes its query require. */
	static TConstArrayView<const UScriptStruct*> GetLinkTypes()
	{
		static const UScriptStruct* Types[] = { FMassEntityLinkFragment::StaticStruct() };
		return Types;
	}

	static TConstArrayView<const UScriptStruct*> GetSparseTypes()
	{
		static const UScriptStruct* Types[] = { FTestFragment_SparseInt::StaticStruct(), FTestFragment_SparseFloat::StaticStruct() };
		return Types;
	}

	UMassLLTProcessorBase* AddProcessorOfClass(const int32 ClassIndex)
	{
		switch (ClassIndex)
		{
		case 0:
			return AddProcessor<UMassLLTProcessor_A>();
		case 1:
			return AddProcessor<UMassLLTProcessor_B>();
		case 2:
			return AddProcessor<UMassLLTProcessor_C>();
		case 3:
			return AddProcessor<UMassLLTProcessor_D>();
		case 4:
			return AddProcessor<UMassLLTProcessor_E>();
		default:
			return AddProcessor<UMassLLTProcessor_F>();
		}
	}

	void GenerateProcessors(FSeededRandom& Random)
	{
		static const TCHAR* const GroupNames[] = { TEXT("G"), TEXT("G.H"), TEXT("G.H.I"), TEXT("K") };
		static constexpr int32 NumProcessorClasses = 6;

		const int32 NumOrderable = 2 + Random.Below(MaxOrderableProcessors - 1);
		for (int32 ProcessorIndex = 0; ProcessorIndex < NumOrderable; ++ProcessorIndex)
		{
			UMassLLTProcessorBase* Processor = OrderableProcessors.Add_GetRef(AddProcessorOfClass(ProcessorIndex % NumProcessorClasses));
			// a class can back one node under its class name plus any number of nodes under their object names
			if (ProcessorIndex >= NumProcessorClasses || Random.Chance(15))
			{
				Processor->SetShouldAllowMultipleInstances(true);
			}
			if (Random.Chance(45))
			{
				Processor->GetMutableExecutionOrder().ExecuteInGroup = GroupNames[Random.Below(static_cast<int32>(UE_ARRAY_COUNT(GroupNames)))];
			}
			if (Random.Chance(30))
			{
				Processor->SetExecutionPriority(static_cast<int16>(Random.Below(3) - 1));
			}
			AddRandomAccess(Random, Processor->EntityQuery, ProcessorDescriptions.AddDefaulted_GetRef());
		}

		if (Random.Chance(35))
		{
			UMassLLTProcessorAutoExecuteQuery* Prunable = AddPrunableProcessor();
			AddRandomAccess(Random, Prunable->EntityQuery, ProcessorDescriptions.AddDefaulted_GetRef());
		}
	}

	void AddRandomAccess(FSeededRandom& Random, FMassEntityQuery& Query, FString& OutDescription)
	{
		if (Random.Chance(8))
		{
			// no requirements at all: the query matches every archetype and the processor conflicts with nothing
			OutDescription = TEXT(" none");
			return;
		}

		auto DrawAccess = [&Random]()
		{
			return Random.Chance(50) ? EMassFragmentAccess::ReadWrite : EMassFragmentAccess::ReadOnly;
		};
		auto DrawPresence = [&Random]()
		{
			return Random.Chance(65) ? EMassFragmentPresence::All : EMassFragmentPresence::Optional;
		};

		// indirect and sparse requirements do not select archetypes, and a query made of nothing else is not valid
		bool bSelectsArchetypes = false;

		for (const UScriptStruct* Type : GetDirectTypes())
		{
			if (Random.Chance(40))
			{
				const EMassFragmentAccess Access = DrawAccess();
				const EMassFragmentPresence Presence = DrawPresence();
				Query.AddRequirement(Type, Access, Presence);
				OutDescription += FString::Printf(TEXT(" %s:%s(%s)"), *Type->GetName(), ToText(Access), ToText(Presence));
				bSelectsArchetypes = true;
			}
		}
		for (const UScriptStruct* Type : GetChunkTypes())
		{
			if (Random.Chance(22))
			{
				const EMassFragmentAccess Access = DrawAccess();
				const EMassFragmentPresence Presence = DrawPresence();
				Query.AddChunkRequirement(Type, Access, Presence);
				OutDescription += FString::Printf(TEXT(" %s:%s(%s)"), *Type->GetName(), ToText(Access), ToText(Presence));
				bSelectsArchetypes = true;
			}
		}
		for (const UScriptStruct* Type : GetSharedTypes())
		{
			if (Random.Chance(22))
			{
				const EMassFragmentAccess Access = DrawAccess();
				const EMassFragmentPresence Presence = DrawPresence();
				Query.AddSharedRequirement(Type, Access, Presence);
				OutDescription += FString::Printf(TEXT(" %s:%s(%s)"), *Type->GetName(), ToText(Access), ToText(Presence));
				bSelectsArchetypes = true;
			}
		}
		for (const UScriptStruct* Type : GetConstSharedTypes())
		{
			if (Random.Chance(12))
			{
				const EMassFragmentPresence Presence = DrawPresence();
				Query.AddConstSharedRequirement(Type, Presence);
				OutDescription += FString::Printf(TEXT(" %s(%s)"), *Type->GetName(), ToText(Presence));
				bSelectsArchetypes = true;
			}
		}
		for (const UScriptStruct* Type : GetTagTypes())
		{
			if (Random.Chance(15))
			{
				const EMassFragmentPresence Presence = Random.Chance(60) ? EMassFragmentPresence::All : EMassFragmentPresence::None;
				Query.AddTagRequirement(Type, Presence);
				OutDescription += FString::Printf(TEXT(" %s(%s)"), *Type->GetName(), ToText(Presence));
				bSelectsArchetypes = true;
			}
		}

		bool bHasIndirectRequirement = false;
		for (const UScriptStruct* Type : GetDirectTypes())
		{
			if (Random.Chance(15))
			{
				const EMassFragmentAccess Access = DrawAccess();
				if (Random.Chance(25))
				{
					// the linked flavor also requires the link const shared fragment, which does select archetypes
					Query.AddLinkedEntityRequirement(Type, Access);
					OutDescription += FString::Printf(TEXT(" linked %s:%s"), *Type->GetName(), ToText(Access));
					bSelectsArchetypes = true;
				}
				else
				{
					Query.AddIndirectFragmentRequirement(Type, Access);
					OutDescription += FString::Printf(TEXT(" indirect %s:%s"), *Type->GetName(), ToText(Access));
					bHasIndirectRequirement = true;
				}
			}
		}

		if (Random.Chance(20))
		{
			const EMassFragmentAccess Access = DrawAccess();
			Query.AddSubsystemRequirement<UMassLLTWorldSubsystem>(Access);
			OutDescription += FString::Printf(TEXT(" WorldSubsystem:%s"), ToText(Access));
		}
		if (Random.Chance(20))
		{
			const EMassFragmentAccess Access = DrawAccess();
			Query.AddSubsystemRequirement<UMassLLTEngineSubsystem>(Access);
			OutDescription += FString::Printf(TEXT(" EngineSubsystem:%s"), ToText(Access));
		}
		if (Random.Chance(20))
		{
			const EMassFragmentAccess Access = DrawAccess();
			Query.AddSubsystemRequirement<UMassLLTParallelSubsystem>(Access);
			OutDescription += FString::Printf(TEXT(" ParallelSubsystem:%s"), ToText(Access));
		}

		bool bHasSparseRequirement = false;
		for (const UScriptStruct* Type : GetSparseTypes())
		{
			if (Random.Chance(15))
			{
				const EMassFragmentPresence Presence = DrawPresence();
				Query.AddSparseRequirement(Type, Presence);
				OutDescription += FString::Printf(TEXT(" sparse %s(%s)"), *Type->GetName(), ToText(Presence));
				bHasSparseRequirement = true;
			}
		}

		if (bSelectsArchetypes == false && (bHasIndirectRequirement || bHasSparseRequirement))
		{
			const UScriptStruct* Type = GetDirectTypes()[Random.Below(GetDirectTypes().Num())];
			Query.AddRequirement(Type, EMassFragmentAccess::ReadOnly, EMassFragmentPresence::All);
			OutDescription += FString::Printf(TEXT(" %s:R(All)"), *Type->GetName());
		}

		if (OutDescription.IsEmpty())
		{
			OutDescription = TEXT(" none");
		}
	}

	void GenerateArchetypes(FSeededRandom& Random)
	{
		// the occasional large family takes the solver's per-node archetype rows past a single 64-bit word
		const int32 NumArchetypes = Random.Chance(6) ? 65 + Random.Below(30) : Random.Below(7);
		for (int32 ArchetypeIndex = 0; ArchetypeIndex < NumArchetypes; ++ArchetypeIndex)
		{
			FMassArchetypeCompositionDescriptor Composition;
			FString& Description = ArchetypeDescriptions.AddDefaulted_GetRef();
			auto AddSome = [&Random, &Composition, &Description](TConstArrayView<const UScriptStruct*> Types, const int32 Percent)
			{
				for (const UScriptStruct* Type : Types)
				{
					if (Random.Chance(Percent))
					{
						Composition.Add(Type);
						Description += FString::Printf(TEXT(" %s"), *Type->GetName());
					}
				}
			};

			AddSome(GetDirectTypes(), 60);
			AddSome(GetChunkTypes(), 45);
			AddSome(GetSharedTypes(), 45);
			AddSome(GetConstSharedTypes(), 35);
			AddSome(GetTagTypes(), 35);
			AddSome(GetLinkTypes(), 25);

			EntityManager->CreateArchetype(Composition);
		}
	}

	void GenerateDeclaredOrder(FSeededRandom& Random, const bool bAllowCycles)
	{
		// every group some processor is in, along with the groups it is nested in, so that each name stands for at least one processor
		TArray<FName> NameableGroups;
		for (const UMassLLTProcessorBase* Processor : OrderableProcessors)
		{
			const FName GroupName = Processor->GetExecutionOrder().ExecuteInGroup;
			if (GroupName.IsNone())
			{
				continue;
			}

			NameableGroups.AddUnique(GroupName);
			FString EnclosingGroup = GroupName.ToString();
			int32 LastDotIndex = INDEX_NONE;
			while (EnclosingGroup.FindLastChar(TEXT('.'), LastDotIndex))
			{
				EnclosingGroup.LeftInline(LastDotIndex);
				NameableGroups.AddUnique(FName(*EnclosingGroup));
			}
		}

		// the prunable processor declares nothing and is never named, so the declared order is settled among the orderable ones
		TArray<FProcessorFacts> OrderableFacts;
		for (UMassLLTProcessorBase* Processor : OrderableProcessors)
		{
			FProcessorFacts& ProcessorFacts = OrderableFacts.AddDefaulted_GetRef();
			ProcessorFacts.Name = GetNodeName(*Processor);
			ProcessorFacts.Processor = Processor;
		}

		TArray<TPair<int32, int32>> Pairs;
		const int32 NumDeclarations = Random.Below(OrderableProcessors.Num() + 2);
		for (int32 DeclarationIndex = 0; DeclarationIndex < NumDeclarations; ++DeclarationIndex)
		{
			UMassLLTProcessorBase* Declarer = OrderableProcessors[Random.Below(OrderableProcessors.Num())];
			FMassProcessorExecutionOrder& ExecutionOrder = Declarer->GetMutableExecutionOrder();
			TArray<FName>& Names = Random.Chance(50) ? ExecutionOrder.ExecuteBefore : ExecutionOrder.ExecuteAfter;
			const FName Name = (NameableGroups.Num() > 0 && Random.Chance(30))
				? NameableGroups[Random.Below(NameableGroups.Num())]
				: OrderableFacts[Random.Below(OrderableFacts.Num())].Name;
			Names.Add(Name);

			GatherDeclaredOrder(OrderableFacts, Pairs);
			const bool bOrdersProcessorAgainstItself = Pairs.ContainsByPredicate([](const TPair<int32, int32>& Pair)
				{
					return Pair.Key == Pair.Value;
				});
			if (bOrdersProcessorAgainstItself || (bAllowCycles == false && IsAcyclic(OrderableFacts.Num(), Pairs) == false))
			{
				Names.Pop(EAllowShrinking::No);
			}
		}

		GatherDeclaredOrder(OrderableFacts, Pairs);
		bDeclaredOrderIsCyclic = IsAcyclic(OrderableFacts.Num(), Pairs) == false;
	}
};

/** What a run over many generated configurations exercised, so that a property that held can be told from one that was never put to the test. */
struct FSweepStatistics
{
	int32 NumConflictObligations = 0;
	int32 NumOrderObligations = 0;
	int32 NumCyclicConfigurations = 0;
	int32 NumPrunedProcessors = 0;
	/** Pairs that conflict on archetype-gated access only, and match no common archetype. */
	int32 NumPairsSparedByDisjointArchetypes = 0;
	/**
	 * Emitted pairs with no dependency path either way.
	 * A solver chaining everything would satisfy the conflict property trivially.
	 */
	int32 NumUnorderedPairs = 0;
	/** Configurations whose nodes matched more than 64 distinct archetypes between them, so the solver's archetype rows span a second word. */
	int32 NumWideConfigurations = 0;
	int32 NumMultiInstanceProcessors = 0;
	/** Conflicting pairs per kind of access, so that every term of NeedsOrder is known to have carried an obligation. */
	int32 NumDirectConflictsOnCommonArchetype = 0;
	int32 NumChunkConflictsOnCommonArchetype = 0;
	int32 NumSharedConflictsOnCommonArchetype = 0;
	int32 NumIndirectConflicts = 0;
	int32 NumSubsystemConflicts = 0;
	int32 NumSparseConflicts = 0;
	/** Conflicting pairs that match no common archetype, which only access reaching past a processor's archetypes can produce. */
	int32 NumConflictsAcrossDisjointArchetypes = 0;
};

void CheckGeneratedConfiguration(const int32 Seed, FSweepStatistics& OutStatistics)
{
	FGeneratedConfiguration Configuration(Seed);
	Configuration.SolveUnderGeneratedSettings();

	const TConstArrayView<FProcessorFacts> Facts = Configuration.Facts;
	const TConstArrayView<FMassProcessorOrderInfo> Result = Configuration.Result;

	TArray<FString> Violations;
	CheckWellFormed(Facts, Result, Violations);
	OutStatistics.NumConflictObligations += CheckConflictsOrdered(Facts, Result, Violations);
	OutStatistics.NumOrderObligations += CheckDeclaredOrderKept(Facts, Result, Violations);

	TSet<FMassArchetypeHandle> MatchedArchetypes;
	for (int32 IndexA = 0; IndexA < Facts.Num(); ++IndexA)
	{
		const FProcessorFacts& FactsA = Facts[IndexA];
		if (FactsA.Archetypes.Num() != FactsA.QueryArchetypes.Num() || FactsA.Archetypes.Includes(FactsA.QueryArchetypes) == false)
		{
			Violations.Add(FString::Printf(TEXT("archetypes: the solver matched %d archetypes for %s, its queries match %d")
				, FactsA.Archetypes.Num(), *FactsA.Name.ToString(), FactsA.QueryArchetypes.Num()));
		}
		if (Configuration.SolveResult.PrunedProcessors.Contains(FactsA.Processor) != FactsA.bPruned)
		{
			Violations.Add(FString::Printf(TEXT("pruning: %s is %s the solver's pruned list, against its pruning setting and matched archetypes")
				, *FactsA.Name.ToString(), FactsA.bPruned ? TEXT("missing from") : TEXT("on")));
		}

		MatchedArchetypes.Append(FactsA.Archetypes);
		OutStatistics.NumPrunedProcessors += FactsA.bPruned ? 1 : 0;
		OutStatistics.NumMultiInstanceProcessors += FactsA.Processor->ShouldAllowMultipleInstances() ? 1 : 0;

		for (int32 IndexB = IndexA + 1; IndexB < Facts.Num(); ++IndexB)
		{
			const FProcessorFacts& FactsB = Facts[IndexB];
			if (FactsA.bPruned || FactsB.bPruned)
			{
				continue;
			}
			OutStatistics.NumUnorderedPairs += AreOrdered(Result, FactsA.Name, FactsB.Name) ? 0 : 1;

			const FMassExecutionRequirements& RequirementsA = FactsA.Requirements;
			const FMassExecutionRequirements& RequirementsB = FactsB.Requirements;
			const bool bArchetypesOverlap = DoArchetypesOverlap(FactsA.Archetypes, FactsB.Archetypes);
			const bool bNeedsOrder = NeedsOrder(RequirementsA, RequirementsB, bArchetypesOverlap);
			OutStatistics.NumPairsSparedByDisjointArchetypes
				+= (bNeedsOrder == false && NeedsOrder(RequirementsA, RequirementsB, /*bArchetypesOverlap=*/true)) ? 1 : 0;
			OutStatistics.NumConflictsAcrossDisjointArchetypes += (bNeedsOrder && bArchetypesOverlap == false) ? 1 : 0;
			OutStatistics.NumDirectConflictsOnCommonArchetype
				+= (bArchetypesOverlap && HasWriteConflict(RequirementsA.Fragments, RequirementsB.Fragments)) ? 1 : 0;
			OutStatistics.NumChunkConflictsOnCommonArchetype
				+= (bArchetypesOverlap && HasWriteConflict(RequirementsA.ChunkFragments, RequirementsB.ChunkFragments)) ? 1 : 0;
			OutStatistics.NumSharedConflictsOnCommonArchetype
				+= (bArchetypesOverlap && HasWriteConflict(RequirementsA.SharedFragments, RequirementsB.SharedFragments)) ? 1 : 0;
			OutStatistics.NumIndirectConflicts
				+= (HasWriteConflict(RequirementsA.IndirectFragments, RequirementsB.IndirectFragments)
					|| HasWriteConflict(RequirementsA.IndirectFragments, RequirementsB.Fragments)
					|| HasWriteConflict(RequirementsA.Fragments, RequirementsB.IndirectFragments)) ? 1 : 0;
			OutStatistics.NumSubsystemConflicts += HasWriteConflict(RequirementsA.RequiredSubsystems, RequirementsB.RequiredSubsystems) ? 1 : 0;
			OutStatistics.NumSparseConflicts += HasWriteConflict(RequirementsA.SparseElements, RequirementsB.SparseElements) ? 1 : 0;
		}
	}
	OutStatistics.NumCyclicConfigurations += Configuration.bDeclaredOrderIsCyclic ? 1 : 0;
	OutStatistics.NumWideConfigurations += MatchedArchetypes.Num() > 64 ? 1 : 0;

	// rendered for a failing seed only, where the seed and the configuration in the message are what reproduces the failure from the log
	const FString Report = Violations.IsEmpty()
		? FString()
		: FString::Printf(TEXT("%s\n%s"), *FString::Join(Violations, TEXT("\n")), *Configuration.Describe());
	INFO(*Report);
	CHECK(Violations.IsEmpty());
}

} // namespace

//-----------------------------------------------------------------------------
// Tests
//-----------------------------------------------------------------------------

TEST_CASE("Mass::Dependency::Property::GeneratedConfigurations", "[Mass][Dependency][Property]")
{
	static const int32 FixedSeeds[] = { 20261129, 2147483647, -1, 123456789, 987654321, 31415926, 27182818, 16180339, 1000003, 777777, 4242, 1337 };
	static constexpr int32 NumSequentialSeeds = 400;

	FSweepStatistics Statistics;
	for (const int32 Seed : FixedSeeds)
	{
		CheckGeneratedConfiguration(Seed, Statistics);
	}
	for (int32 Seed = 0; Seed < NumSequentialSeeds; ++Seed)
	{
		CheckGeneratedConfiguration(Seed, Statistics);
	}

	// a property that no seed put to the test would pass vacuously, so each kind of input the checks depend on has to have occurred
	CHECK(Statistics.NumConflictObligations > 0);
	CHECK(Statistics.NumOrderObligations > 0);
	CHECK(Statistics.NumCyclicConfigurations > 0);
	CHECK(Statistics.NumPrunedProcessors > 0);
	CHECK(Statistics.NumPairsSparedByDisjointArchetypes > 0);
	CHECK(Statistics.NumUnorderedPairs > 0);
	CHECK(Statistics.NumWideConfigurations > 0);
	CHECK(Statistics.NumMultiInstanceProcessors > 0);
	CHECK(Statistics.NumDirectConflictsOnCommonArchetype > 0);
	CHECK(Statistics.NumChunkConflictsOnCommonArchetype > 0);
	CHECK(Statistics.NumSharedConflictsOnCommonArchetype > 0);
	CHECK(Statistics.NumIndirectConflicts > 0);
	CHECK(Statistics.NumSubsystemConflicts > 0);
	CHECK(Statistics.NumSparseConflicts > 0);
	CHECK(Statistics.NumConflictsAcrossDisjointArchetypes > 0);
}

/**
 * Negative control for the checks on a result: each one has to reject a real result corrupted in a way it guards against,
 * and the conflict and declared order checks have to keep accepting a corruption that is the other's business.
 * The corruptions do not reach the pruned-yet-emitted branch of CheckWellFormed, which needs a pruned processor.
 */
TEST_CASE_METHOD(FSolverPropertyFixture, "Mass::Dependency::Property::ChecksRejectCorruptedResults", "[Mass][Dependency][Property]")
{
	// two writers of one chunk fragment over a common archetype: one conflict, hence one edge between them
	UMassLLTProcessorBase* WriterA = AddProcessor<UMassLLTProcessor_A>();
	UMassLLTProcessorBase* WriterB = AddProcessor<UMassLLTProcessor_B>();
	for (UMassLLTProcessorBase* Writer : { WriterA, WriterB })
	{
		Writer->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		Writer->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);
	}
	// two processors without any access: one declared pair, hence one edge between them
	UMassLLTProcessorBase* Earlier = AddProcessor<UMassLLTProcessor_C>();
	UMassLLTProcessorBase* Later = AddProcessor<UMassLLTProcessor_D>();
	Later->GetMutableExecutionOrder().ExecuteAfter.Add(GetNodeName(*Earlier));

	EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct(), FTestChunkFragment_Int::StaticStruct() });

	Solve();

	struct FVerdict
	{
		bool bWellFormed = false;
		TArray<FString> WellFormednessViolations;
		bool bConflictsOrdered = false;
		bool bDeclaredOrderKept = false;
		int32 NumConflictObligations = 0;
		int32 NumOrderObligations = 0;
	};
	auto Judge = [this](TConstArrayView<FMassProcessorOrderInfo> Candidate)
	{
		FVerdict Verdict;
		TArray<FString> Violations;
		CheckWellFormed(Facts, Candidate, Violations);
		Verdict.bWellFormed = Violations.IsEmpty();
		Verdict.WellFormednessViolations = MoveTemp(Violations);
		Violations.Reset();
		Verdict.NumConflictObligations = CheckConflictsOrdered(Facts, Candidate, Violations);
		Verdict.bConflictsOrdered = Violations.IsEmpty();
		Violations.Reset();
		Verdict.NumOrderObligations = CheckDeclaredOrderKept(Facts, Candidate, Violations);
		Verdict.bDeclaredOrderKept = Violations.IsEmpty();
		return Verdict;
	};
	auto ReportsWellFormedness = [](const FVerdict& Verdict, const TCHAR* Fragment)
	{
		return Verdict.WellFormednessViolations.ContainsByPredicate([Fragment](const FString& Violation)
			{
				return Violation.Contains(Fragment);
			});
	};
	auto FindEntryIndex = [](TConstArrayView<FMassProcessorOrderInfo> Candidate, const UMassProcessor* Processor)
	{
		return Candidate.IndexOfByPredicate([Processor](const FMassProcessorOrderInfo& Entry)
			{
				return Entry.Processor == Processor;
			});
	};

	const FVerdict Untouched = Judge(Result);
	INFO("The untouched result is expected to pass every check, each with exactly one obligation");
	CHECK((Untouched.bWellFormed && Untouched.bConflictsOrdered && Untouched.bDeclaredOrderKept));
	CHECK(Untouched.NumConflictObligations == 1);
	CHECK(Untouched.NumOrderObligations == 1);

	// the entries the corruptions below edit
	// without all four of them the indexing below would go out of bounds
	const int32 WriterAIndex = FindEntryIndex(Result, WriterA);
	const int32 WriterBIndex = FindEntryIndex(Result, WriterB);
	const int32 EarlierIndex = FindEntryIndex(Result, Earlier);
	const int32 LaterIndex = FindEntryIndex(Result, Later);
	REQUIRE((WriterAIndex != INDEX_NONE && WriterBIndex != INDEX_NONE && EarlierIndex != INDEX_NONE && LaterIndex != INDEX_NONE));
	const int32 WaitingWriterIndex = Result[WriterAIndex].Dependencies.Contains(Result[WriterBIndex].Name) ? WriterAIndex : WriterBIndex;
	const int32 FirstWriterIndex = WaitingWriterIndex == WriterAIndex ? WriterBIndex : WriterAIndex;

	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		const int32 NumRemoved = Corrupted[WaitingWriterIndex].Dependencies.Remove(Corrupted[FirstWriterIndex].Name);
		INFO("The edge between the two writers is expected to be there to remove");
		CHECK(NumRemoved == 1);

		const FVerdict Verdict = Judge(Corrupted);
		INFO("Dropping the edge between the two writers is expected to fail the conflict check alone");
		CHECK_FALSE(Verdict.bConflictsOrdered);
		CHECK((Verdict.bWellFormed && Verdict.bDeclaredOrderKept));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		const int32 NumRemoved = Corrupted[LaterIndex].Dependencies.Remove(Corrupted[EarlierIndex].Name);
		INFO("The edge for the declared pair is expected to be there to remove");
		CHECK(NumRemoved == 1);

		const FVerdict Verdict = Judge(Corrupted);
		INFO("Dropping the edge for the declared pair is expected to fail the declared order check alone");
		CHECK_FALSE(Verdict.bDeclaredOrderKept);
		CHECK((Verdict.bWellFormed && Verdict.bConflictsOrdered));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		// the copy has to outlive the Add, which may reallocate the array the entry lives in
		const FMassProcessorOrderInfo Duplicate = Corrupted[EarlierIndex];
		Corrupted.Add(Duplicate);
		INFO("An entry emitted twice is expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("is expected exactly once, emitted 2 times")));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		Corrupted.RemoveAt(LaterIndex);
		INFO("A missing entry is expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("is expected exactly once, emitted 0 times")));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		Algo::Reverse(Corrupted);
		INFO("Dependencies naming later entries are expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("which is not an earlier entry")));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		Corrupted[EarlierIndex].Dependencies.Add(TEXT("NoSuchEntry"));
		INFO("A dependency naming no entry is expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("depends on NoSuchEntry")));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		Corrupted[LaterIndex].Dependencies.Add(Corrupted[EarlierIndex].Name);
		INFO("A dependency listed twice is expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("twice")));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		Corrupted[LaterIndex].SequenceIndex = Corrupted[EarlierIndex].SequenceIndex;
		INFO("A sequence index not above a dependency's is expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("has sequence index")));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		Corrupted[EarlierIndex].Processor = Later;
		INFO("An entry carrying another processor is expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("with a processor other than the one of that name")));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		Corrupted[EarlierIndex].NodeType = FMassProcessorOrderInfo::EDependencyNodeType::GroupStart;
		INFO("An entry emitted as a group node is expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("is not emitted as a processor node")));
	}
	{
		TArray<FMassProcessorOrderInfo> Corrupted = Result;
		FMassProcessorOrderInfo& Stray = Corrupted.AddDefaulted_GetRef();
		Stray.Name = TEXT("NoSuchProcessor");
		Stray.NodeType = FMassProcessorOrderInfo::EDependencyNodeType::Processor;
		Stray.SequenceIndex = 1;
		INFO("An entry naming no input processor is expected to be reported as such");
		CHECK(ReportsWellFormedness(Judge(Corrupted), TEXT("NoSuchProcessor is emitted but names no input processor")));
	}
}

/**
 * Negative control for NeedsOrder itself: each kind of access has to raise a conflict on its own,
 * and the archetype-gated kinds have to stop doing so once the two processors match no common archetype.
 */
TEST_CASE("Mass::Dependency::Property::ConflictPredicateTerms", "[Mass][Dependency][Property]")
{
	// what one side of a pair accesses, by the member of FMassExecutionRequirements it lands in
	enum class EAccessKind : uint8
	{
		Direct,
		Indirect,
		Chunk,
		Shared,
		Subsystem,
		Sparse
	};
	auto MakeRequirements = [](const EAccessKind Kind, const bool bWrite)
	{
		FMassExecutionRequirements Requirements;
		const uint32 Operation = bWrite ? EMassAccessOperation::Write : EMassAccessOperation::Read;
		switch (Kind)
		{
		case EAccessKind::Direct:
			Requirements.Fragments[Operation].Add<FTestFragment_Int>();
			break;
		case EAccessKind::Indirect:
			Requirements.IndirectFragments[Operation].Add<FTestFragment_Int>();
			break;
		case EAccessKind::Chunk:
			Requirements.ChunkFragments[Operation].Add<FTestChunkFragment_Int>();
			break;
		case EAccessKind::Shared:
			Requirements.SharedFragments[Operation].Add<FTestSharedFragment_Int>();
			break;
		case EAccessKind::Subsystem:
			Requirements.RequiredSubsystems[Operation].Add<FMassSystem_LLTWorldSubsystem>();
			break;
		case EAccessKind::Sparse:
			Requirements.SparseElements[Operation].Add(FTestFragment_SparseInt::StaticStruct());
			break;
		}
		return Requirements;
	};

	struct FExpectation
	{
		EAccessKind KindA;
		EAccessKind KindB;
		/** Whether a write on either side conflicts when the two processors match no common archetype. */
		bool bConflictsAcrossDisjointArchetypes;
	};
	static const FExpectation Expectations[] = {
		{ EAccessKind::Direct, EAccessKind::Direct, false }
		, { EAccessKind::Chunk, EAccessKind::Chunk, false }
		, { EAccessKind::Shared, EAccessKind::Shared, false }
		, { EAccessKind::Indirect, EAccessKind::Indirect, true }
		, { EAccessKind::Indirect, EAccessKind::Direct, true }
		, { EAccessKind::Direct, EAccessKind::Indirect, true }
		, { EAccessKind::Subsystem, EAccessKind::Subsystem, true }
		, { EAccessKind::Sparse, EAccessKind::Sparse, true }
	};

	for (const FExpectation& Expectation : Expectations)
	{
		CAPTURE(static_cast<int32>(Expectation.KindA), static_cast<int32>(Expectation.KindB));
		for (const bool bWriteA : { false, true })
		{
			for (const bool bWriteB : { false, true })
			{
				CAPTURE(bWriteA, bWriteB);
				const FMassExecutionRequirements RequirementsA = MakeRequirements(Expectation.KindA, bWriteA);
				const FMassExecutionRequirements RequirementsB = MakeRequirements(Expectation.KindB, bWriteB);
				const bool bEitherWrites = bWriteA || bWriteB;

				CHECK(NeedsOrder(RequirementsA, RequirementsB, /*bArchetypesOverlap=*/true) == bEitherWrites);
				CHECK(NeedsOrder(RequirementsA, RequirementsB, /*bArchetypesOverlap=*/false)
					== (bEitherWrites && Expectation.bConflictsAcrossDisjointArchetypes));
			}
		}
	}

	// kinds that name different elements never conflict with each other, and const shared fragments and tags never conflict at all
	CHECK_FALSE(NeedsOrder(MakeRequirements(EAccessKind::Direct, true), MakeRequirements(EAccessKind::Chunk, true), /*bArchetypesOverlap=*/true));
	CHECK_FALSE(NeedsOrder(MakeRequirements(EAccessKind::Shared, true), MakeRequirements(EAccessKind::Sparse, true), /*bArchetypesOverlap=*/true));
	FMassExecutionRequirements ConstSharedAndTags;
	ConstSharedAndTags.ConstSharedFragments.Read.Add<FTestConstSharedFragment_Int>();
	ConstSharedAndTags.RequiredAllTags.Add<FTestTag_A>();
	CHECK_FALSE(NeedsOrder(ConstSharedAndTags, ConstSharedAndTags, /*bArchetypesOverlap=*/true));
}

namespace
{

enum class EOrderRelay : uint8
{
	/** A processor that takes part in the solve. */
	LiveProcessor,
	/** A processor handed to the solver and pruned by it. */
	PrunedProcessor,
	/** A name that neither a processor nor a group carries. */
	AbsentName
};

struct FRelayedOrderOutcome
{
	int32 NumEmitted = 0;
	bool bRelayPruned = false;
	bool bSuccessorWaitsForPredecessor = false;
	bool bPredecessorWaitsForSuccessor = false;
};

/** Solves a predecessor declared to run before the relay and a successor declared to run after it, neither with any access. */
FRelayedOrderOutcome SolveRelayedOrder(const EOrderRelay Relay, const bool bSuccessorFirst)
{
	FSolverPropertyFixture Fixture;

	UMassLLTProcessorBase* Predecessor = NewTestProcessor<UMassLLTProcessor_A>(Fixture.EntityManager);
	UMassLLTProcessorBase* Successor = NewTestProcessor<UMassLLTProcessor_B>(Fixture.EntityManager);
	Fixture.Processors.Add(bSuccessorFirst ? Successor : Predecessor);
	Fixture.Processors.Add(bSuccessorFirst ? Predecessor : Successor);

	FName RelayName = TEXT("AbsentRelay");
	UMassProcessor* RelayProcessor = nullptr;
	if (Relay != EOrderRelay::AbsentName)
	{
		UMassLLTProcessorAutoExecuteQuery* Prunable = Fixture.AddPrunableProcessor();
		Prunable->EntityQuery.AddRequirement<FTestFragment_Large>(EMassFragmentAccess::ReadOnly);
		RelayProcessor = Prunable;
		RelayName = GetNodeName(*Prunable);
		// the one archetype decides the relay's fate: it survives only when the archetype carries the fragment its query requires
		Fixture.EntityManager->CreateArchetype({ Relay == EOrderRelay::LiveProcessor
			? FTestFragment_Large::StaticStruct()
			: FTestFragment_Int::StaticStruct() });
	}

	Predecessor->GetMutableExecutionOrder().ExecuteBefore.Add(RelayName);
	Successor->GetMutableExecutionOrder().ExecuteAfter.Add(RelayName);

	Fixture.Solve();

	FRelayedOrderOutcome Outcome;
	Outcome.NumEmitted = Fixture.Result.Num();
	Outcome.bRelayPruned = RelayProcessor != nullptr && Fixture.SolveResult.PrunedProcessors.Contains(RelayProcessor);
	Outcome.bSuccessorWaitsForPredecessor = HasDependencyPath(Fixture.Result, GetNodeName(*Successor), GetNodeName(*Predecessor));
	Outcome.bPredecessorWaitsForSuccessor = HasDependencyPath(Fixture.Result, GetNodeName(*Predecessor), GetNodeName(*Successor));
	return Outcome;
}

} // namespace

/**
 * Pins what happens to "A before X" plus "B after X" when X does not take part in the solve.
 * The last two blocks document a known gap rather than intended behavior:
 * the solver keeps a node for an absent name and for a pruned processor so that the order declared through it survives,
 * yet B ends up not waiting for A.
 */
TEST_CASE("Mass::Dependency::Property::OrderNotRelayedThroughAbsentNode", "[Mass][Dependency][Property]")
{
	for (const bool bSuccessorFirst : { false, true })
	{
		{
			const FRelayedOrderOutcome Outcome = SolveRelayedOrder(EOrderRelay::LiveProcessor, bSuccessorFirst);
			INFO("A relay whose query matches an archetype is expected to take part in the solve");
			CHECK_FALSE(Outcome.bRelayPruned);
			CHECK(Outcome.NumEmitted == 3);
			INFO("Order declared through a live processor is expected to be kept");
			CHECK(Outcome.bSuccessorWaitsForPredecessor);
		}
		{
			const FRelayedOrderOutcome Outcome = SolveRelayedOrder(EOrderRelay::PrunedProcessor, bSuccessorFirst);
			INFO("A relay whose query matches no archetype is expected to be pruned");
			CHECK(Outcome.bRelayPruned);
			CHECK(Outcome.NumEmitted == 2);
			INFO("Order declared through a pruned processor is currently not kept");
			CHECK_FALSE(Outcome.bSuccessorWaitsForPredecessor);
			CHECK_FALSE(Outcome.bPredecessorWaitsForSuccessor);
		}
		{
			const FRelayedOrderOutcome Outcome = SolveRelayedOrder(EOrderRelay::AbsentName, bSuccessorFirst);
			CHECK(Outcome.NumEmitted == 2);
			INFO("Order declared through a name nothing carries is currently not kept");
			CHECK_FALSE(Outcome.bSuccessorWaitsForPredecessor);
			CHECK_FALSE(Outcome.bPredecessorWaitsForSuccessor);
		}
	}
}

namespace
{

/** What a solve of two writers of one chunk fragment shows, see SolveWritersPastFirstWord. */
struct FPastFirstWordOutcome
{
	/** The lowest bit index the solver gave an archetype either writer matched, INDEX_NONE when they match none. */
	int32 LowestWriterArchetypeIndex = INDEX_NONE;
	bool bArchetypesOverlap = false;
	/** Whether the writers have a common archetype and the solver numbers every common one at 64 or above. */
	bool bOverlapPastFirstWordOnly = false;
	/** Whether the writers' only conflict is archetype-gated: it calls for an order with a common archetype and for none without. */
	bool bConflictIsArchetypeGatedOnly = false;
	bool bOrdered = false;
};

/**
 * Solves a processor matching 64 archetypes ahead of two writers of one chunk fragment, which match none of those 64.
 * Chunk fragment access is archetype-gated with nothing mirroring it into an ungated bucket, unlike direct fragment access,
 * so whether the writers get ordered rests on the overlap test of their archetype rows alone.
 * @param bShareArchetype	Whether the writers match a common archetype, or one archetype each.
 */
FPastFirstWordOutcome SolveWritersPastFirstWord(const bool bShareArchetype)
{
	FSolverPropertyFixture Fixture;

	// handed to the solver first so that its archetypes are meant to take the first word, which the outcome reports rather than assumes
	UMassLLTProcessorBase* Filler = Fixture.AddProcessor<UMassLLTProcessor_C>();
	Filler->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	UMassLLTProcessorBase* WriterA = Fixture.AddProcessor<UMassLLTProcessor_A>();
	UMassLLTProcessorBase* WriterB = Fixture.AddProcessor<UMassLLTProcessor_B>();
	for (UMassLLTProcessorBase* Writer : { WriterA, WriterB })
	{
		Writer->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Writer->EntityQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadWrite);
	}
	WriterA->EntityQuery.AddTagRequirement<FTestTag_A>(EMassFragmentPresence::All);
	if (bShareArchetype == false)
	{
		WriterB->EntityQuery.AddTagRequirement<FTestTag_A>(EMassFragmentPresence::None);
	}

	// FTestFragment_Int with every subset of six other types: the 64 archetypes only the filler matches
	const TArray<const UScriptStruct*> OptionalTypes = {
		FTestFragment_Bool::StaticStruct()
		, FTestFragment_Large::StaticStruct()
		, FTestTag_A::StaticStruct()
		, FTestTag_B::StaticStruct()
		, FTestTag_C::StaticStruct()
		, FTestTag_D::StaticStruct()
	};
	for (int32 Subset = 0; Subset < (1 << OptionalTypes.Num()); ++Subset)
	{
		TArray<const UScriptStruct*> Composition({ FTestFragment_Int::StaticStruct() });
		for (int32 TypeIndex = 0; TypeIndex < OptionalTypes.Num(); ++TypeIndex)
		{
			if (Subset & (1 << TypeIndex))
			{
				Composition.Add(OptionalTypes[TypeIndex]);
			}
		}
		Fixture.EntityManager->CreateArchetype(Composition);
	}
	// WriterA matches the tagged archetype, WriterB the untagged one and, unless it excludes the tag, the tagged one too
	Fixture.EntityManager->CreateArchetype({ FTestFragment_Float::StaticStruct(), FTestChunkFragment_Int::StaticStruct() });
	Fixture.EntityManager->CreateArchetype({ FTestFragment_Float::StaticStruct(), FTestChunkFragment_Int::StaticStruct()
		, FTestTag_A::StaticStruct() });

	Fixture.Solve();

	// Facts follow the order of Processors
	const FProcessorFacts& FactsA = Fixture.Facts[1];
	const FProcessorFacts& FactsB = Fixture.Facts[2];

	FPastFirstWordOutcome Outcome;
	for (const TSet<FMassArchetypeHandle>* Archetypes : { &FactsA.Archetypes, &FactsB.Archetypes })
	{
		for (const FMassArchetypeHandle& Archetype : *Archetypes)
		{
			const int32 ArchetypeIndex = Fixture.SolverArchetypeIndices.FindChecked(Archetype);
			Outcome.LowestWriterArchetypeIndex = Outcome.LowestWriterArchetypeIndex == INDEX_NONE
				? ArchetypeIndex
				: FMath::Min(Outcome.LowestWriterArchetypeIndex, ArchetypeIndex);
		}
	}
	Outcome.bArchetypesOverlap = DoArchetypesOverlap(FactsA.Archetypes, FactsB.Archetypes);
	Outcome.bOverlapPastFirstWordOnly = DoArchetypesOverlapPastFirstWordOnly(FactsA.Archetypes, FactsB.Archetypes, Fixture.SolverArchetypeIndices);
	Outcome.bConflictIsArchetypeGatedOnly = NeedsOrder(FactsA.Requirements, FactsB.Requirements, /*bArchetypesOverlap=*/true)
		&& NeedsOrder(FactsA.Requirements, FactsB.Requirements, /*bArchetypesOverlap=*/false) == false;
	Outcome.bOrdered = AreOrdered(Fixture.Result, FactsA.Name, FactsB.Name);
	return Outcome;
}

} // namespace

/**
 * Two writers whose only reason to be ordered is a common archetype the solver numbers past the first 64-bit word of its archetype rows,
 * so an overlap test reading the first word alone leaves them unordered.
 * The control gives each writer an archetype of its own, past the first word as well, and expects them left unordered,
 * which shows the order comes from the overlap test rather than from the solver ordering the writers anyway.
 */
TEST_CASE("Mass::Dependency::Property::ConflictOnArchetypePastFirstWord", "[Mass][Dependency][Property]")
{
	{
		const FPastFirstWordOutcome Outcome = SolveWritersPastFirstWord(/*bShareArchetype=*/true);
		INFO("Every archetype the writers match is expected to be numbered past the first word");
		CHECK(Outcome.LowestWriterArchetypeIndex >= 64);
		INFO("The writers are expected to have a common archetype, all of them numbered past the first word");
		CHECK(Outcome.bOverlapPastFirstWordOnly);
		INFO("The only conflict of the writers is expected to be one that a common archetype gates");
		CHECK(Outcome.bConflictIsArchetypeGatedOnly);
		INFO("Writers with a common archetype are expected to be ordered");
		CHECK(Outcome.bOrdered);
	}
	{
		const FPastFirstWordOutcome Outcome = SolveWritersPastFirstWord(/*bShareArchetype=*/false);
		INFO("Every archetype the writers match is expected to be numbered past the first word");
		CHECK(Outcome.LowestWriterArchetypeIndex >= 64);
		INFO("Writers excluding each other's archetype are expected to have no common one");
		CHECK_FALSE(Outcome.bArchetypesOverlap);
		INFO("The only conflict of the writers is expected to be one that a common archetype gates");
		CHECK(Outcome.bConflictIsArchetypeGatedOnly);
		INFO("Writers without a common archetype are expected to be left unordered");
		CHECK_FALSE(Outcome.bOrdered);
	}
}

} // namespace UE::Mass::LLT::DependencySolverProperty

UE_ENABLE_OPTIMIZATION_SHIP
