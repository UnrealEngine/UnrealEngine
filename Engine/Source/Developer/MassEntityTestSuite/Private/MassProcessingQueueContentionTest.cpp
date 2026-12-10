// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/EntityManager.h"
#include "Mass/ProcessingQueue.h"
#include "MassEntityTestTypes.h"

// FProcessingQueue::DebugHasGlobalContention is the only way to read the queue's contention matrix,
// and it is declared only with WITH_MASSENTITY_DEBUG
#if WITH_MASSENTITY_DEBUG

//-----------------------------------------------------------------------------
// Which contenders the processing queue's contention matrix marks as mutually exclusive on account of shared fragment access.
// A mutable shared fragment value is referenced by chunks of any number of archetypes,
// so access to one shared fragment type has to be exclusive regardless of the chunks involved whenever at least one side writes it.
//
// Every query here reads one regular fragment the other processor's query excludes,
// so the two queries never match the same archetype and regular fragment access can't be what makes them contend.
// No processor declares a subsystem or an entity creation requirement unless the case is about that.
//-----------------------------------------------------------------------------
namespace FMassProcessingQueueContentionTest
{

/** Two processors, each with a single query, in a queue of their own. */
struct FProcessorPair
{
	using FConfigureQuery = TFunctionRef<void(FMassEntityQuery& Query)>;

	FProcessorPair(const TSharedPtr<FMassEntityManager>& EntityManager, FConfigureQuery ConfigureQueryA, FConfigureQuery ConfigureQueryB)
	{
		ProcessorA = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		ProcessorA->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		ProcessorA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::None, EMassFragmentPresence::None);
		ConfigureQueryA(ProcessorA->EntityQuery);

		ProcessorB = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		ProcessorB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcessorB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::None, EMassFragmentPresence::None);
		ConfigureQueryB(ProcessorB->EntityQuery);

		UMassProcessor* Processors[] = { ProcessorA, ProcessorB };
		Queue.SetProcessors(Processors);
	}

	/** Index of the only query each processor owns. */
	static constexpr int32 Chunks = 0;
	/** Stands for a processor's execute function. */
	static constexpr int32 ExecuteFunction = INDEX_NONE;
	/** A query index neither processor owns. */
	static constexpr int32 UnownedQuery = Chunks + 1;

	bool AreExclusive(const int32 ContenderA, const int32 ContenderB) const
	{
		return Queue.DebugHasGlobalContention(ProcessorA, ContenderA, ProcessorB, ContenderB);
	}

	/** Same pair of contenders with the processors swapped. */
	bool AreExclusiveReversed(const int32 ContenderB, const int32 ContenderA) const
	{
		return Queue.DebugHasGlobalContention(ProcessorB, ContenderB, ProcessorA, ContenderA);
	}

	UE::Mass::FProcessingQueue Queue;
	UMassTestProcessorBase* ProcessorA = nullptr;
	UMassTestProcessorBase* ProcessorB = nullptr;
};

template<typename TSharedFragment>
void ReadShared(FMassEntityQuery& Query)
{
	Query.AddSharedRequirement<TSharedFragment>(EMassFragmentAccess::ReadOnly);
}

template<typename TSharedFragment>
void WriteShared(FMassEntityQuery& Query)
{
	Query.AddSharedRequirement<TSharedFragment>(EMassFragmentAccess::ReadWrite);
}

void NoExtraRequirements(FMassEntityQuery&)
{
}

/**
 * Processor A owns two queries, of which only the first writes FTestSharedFragment_Float, and processor B's only query reads it.
 * A's second query declares no shared fragment at all, so it can contend with B's query only through requirements aggregation.
 */
struct FTwoQueryWriterVsReader
{
	FTwoQueryWriterVsReader(const TSharedPtr<FMassEntityManager>& EntityManager, const bool bAggregateRequirements)
	{
		ProcessorA = NewTestProcessor<UMassTestProcessor_TwoQueries>(EntityManager);
		ProcessorA->SetAggregateRequirements(bAggregateRequirements);
		for (FMassEntityQuery* Query : { &ProcessorA->EntityQuery, &ProcessorA->SecondQuery })
		{
			Query->AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			Query->AddRequirement<FTestFragment_Int>(EMassFragmentAccess::None, EMassFragmentPresence::None);
		}
		WriteShared<FTestSharedFragment_Float>(ProcessorA->EntityQuery);

		ProcessorB = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		ProcessorB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcessorB->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::None, EMassFragmentPresence::None);
		ReadShared<FTestSharedFragment_Float>(ProcessorB->EntityQuery);

		UMassProcessor* Processors[] = { ProcessorA, ProcessorB };
		Queue.SetProcessors(Processors);
	}

	/** Indices of processor A's queries. */
	static constexpr int32 WritingQuery = 0;
	static constexpr int32 PlainQuery = 1;
	/** Index of processor B's only query. */
	static constexpr int32 ReaderQuery = 0;

	/** Whether the chunks of the given query of processor A and the chunks of processor B's query are mutually exclusive. */
	bool ExcludesReaderChunks(const int32 QueryIndexA) const
	{
		return Queue.DebugHasGlobalContention(ProcessorA, QueryIndexA, ProcessorB, ReaderQuery);
	}

	UE::Mass::FProcessingQueue Queue;
	UMassTestProcessor_TwoQueries* ProcessorA = nullptr;
	UMassTestProcessorBase* ProcessorB = nullptr;
};

struct FQueueContention_SharedReaderVsWriter : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FProcessorPair Pair(EntityManager, &ReadShared<FTestSharedFragment_Float>, &WriteShared<FTestSharedFragment_Float>);

		AITEST_TRUE("Chunks reading a mutable shared fragment type exclude chunks writing it, whatever the archetypes"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_SharedReaderVsWriter, "System.Mass.ProcessingQueue.Contention.SharedFragment.ReaderVsWriter");

struct FQueueContention_SharedWriterVsWriter : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FProcessorPair Pair(EntityManager, &WriteShared<FTestSharedFragment_Float>, &WriteShared<FTestSharedFragment_Float>);

		AITEST_TRUE("Chunks writing a mutable shared fragment type exclude other chunks writing it, whatever the archetypes"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_SharedWriterVsWriter, "System.Mass.ProcessingQueue.Contention.SharedFragment.WriterVsWriter");

struct FQueueContention_SharedReaderVsReader : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FProcessorPair Pair(EntityManager, &ReadShared<FTestSharedFragment_Float>, &ReadShared<FTestSharedFragment_Float>);

		AITEST_FALSE("Chunks reading one mutable shared fragment type stay concurrent"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
		AITEST_FALSE("A reader's execute function stays concurrent with the other reader's chunks"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
		AITEST_FALSE("A reader's chunks stay concurrent with the other reader's execute function"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::ExecuteFunction));
		AITEST_FALSE("The readers' execute functions stay concurrent"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_SharedReaderVsReader, "System.Mass.ProcessingQueue.Contention.SharedFragment.ReaderVsReader");

struct FQueueContention_SharedWritersOfDifferentTypes : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FProcessorPair Pair(EntityManager, &WriteShared<FTestSharedFragment_Float>, &WriteShared<FTestSharedFragment_Array>);

		AITEST_FALSE("Chunks writing two different mutable shared fragment types stay concurrent"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
		AITEST_FALSE("A writer's execute function stays concurrent with chunks writing another type"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
		AITEST_FALSE("A writer's chunks stay concurrent with the execute function of a writer of another type"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::ExecuteFunction));
		AITEST_FALSE("The execute functions of writers of two different types stay concurrent"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_SharedWritersOfDifferentTypes
	, "System.Mass.ProcessingQueue.Contention.SharedFragment.WritersOfDifferentTypes");

struct FQueueContention_ConstSharedReaders : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		auto ReadConstShared = [](FMassEntityQuery& Query)
			{
				Query.AddConstSharedRequirement<FTestConstSharedFragment_Int>();
			};
		const FProcessorPair Pair(EntityManager, ReadConstShared, ReadConstShared);

		// a const shared fragment can only be read
		AITEST_FALSE("Chunks using one const shared fragment type stay concurrent"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
		AITEST_FALSE("An execute function stays concurrent with chunks using the same const shared fragment type"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
		AITEST_FALSE("Chunks stay concurrent with an execute function using the same const shared fragment type"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::ExecuteFunction));
		AITEST_FALSE("Execute functions using one const shared fragment type stay concurrent"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_ConstSharedReaders, "System.Mass.ProcessingQueue.Contention.SharedFragment.ConstSharedReaders");

// A processor's execute function can touch the shared fragment values its queries declare outside of any query,
// so it takes part in the exclusion the same way the query's chunks do.
struct FQueueContention_SharedExecuteFunction : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FProcessorPair Pair(EntityManager, &WriteShared<FTestSharedFragment_Float>, &ReadShared<FTestSharedFragment_Float>);

		AITEST_TRUE("The writer's execute function excludes the reader's chunks"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
		AITEST_TRUE("The reader's execute function excludes the writer's chunks"
			, Pair.AreExclusiveReversed(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
		AITEST_TRUE("The writer's execute function excludes the reader's execute function"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_SharedExecuteFunction, "System.Mass.ProcessingQueue.Contention.SharedFragment.ExecuteFunction");

// With bAggregateRequirements set every query of a processor takes on the access all of the processor's queries declare,
// so a query with no shared fragment requirement inherits the shared fragment write of its sibling.
struct FQueueContention_SharedAggregatedRequirements : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		{
			const FTwoQueryWriterVsReader Aggregated(EntityManager, /*bAggregateRequirements=*/true);

			AITEST_TRUE("With aggregation, chunks of the writer's query declaring no shared fragment exclude the reader's chunks"
				, Aggregated.ExcludesReaderChunks(FTwoQueryWriterVsReader::PlainQuery));
			AITEST_TRUE("With aggregation, chunks of the query writing the shared fragment exclude the reader's chunks"
				, Aggregated.ExcludesReaderChunks(FTwoQueryWriterVsReader::WritingQuery));
		}
		{
			const FTwoQueryWriterVsReader Separate(EntityManager, /*bAggregateRequirements=*/false);

			AITEST_FALSE("Without aggregation, chunks of the writer's query declaring no shared fragment stay concurrent with the reader's chunks"
				, Separate.ExcludesReaderChunks(FTwoQueryWriterVsReader::PlainQuery));
			AITEST_TRUE("Without aggregation, chunks of the query writing the shared fragment still exclude the reader's chunks"
				, Separate.ExcludesReaderChunks(FTwoQueryWriterVsReader::WritingQuery));
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_SharedAggregatedRequirements
	, "System.Mass.ProcessingQueue.Contention.SharedFragment.AggregatedRequirements");

//-----------------------------------------------------------------------------
// Controls: the answers above mean something only if the seam tells the two outcomes apart on rules that have nothing to do with shared fragments.
//-----------------------------------------------------------------------------
struct FQueueContention_ControlUnrelatedRequirements : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FProcessorPair Pair(EntityManager, &NoExtraRequirements, &NoExtraRequirements);

		AITEST_FALSE("Chunks of queries with nothing in common stay concurrent"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
		AITEST_FALSE("An execute function stays concurrent with chunks of an unrelated query"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
		AITEST_FALSE("Chunks stay concurrent with the execute function of an unrelated processor"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::ExecuteFunction));
		AITEST_FALSE("Execute functions of unrelated processors stay concurrent"
			, Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));

		AITEST_FALSE("A query index the processor doesn't own names no contender"
			, Pair.AreExclusive(FProcessorPair::UnownedQuery, FProcessorPair::Chunks));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_ControlUnrelatedRequirements, "System.Mass.ProcessingQueue.Contention.Control.UnrelatedRequirements");

struct FQueueContention_ControlIndirectWriteVsDirectRead : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		auto WriteLargeIndirectly = [](FMassEntityQuery& Query)
			{
				Query.AddIndirectFragmentRequirement<FTestFragment_Large>(EMassFragmentAccess::ReadWrite);
			};
		auto ReadLargeDirectly = [](FMassEntityQuery& Query)
			{
				Query.AddRequirement<FTestFragment_Large>(EMassFragmentAccess::ReadOnly);
			};
		const FProcessorPair Pair(EntityManager, WriteLargeIndirectly, ReadLargeDirectly);

		AITEST_TRUE("Chunks writing a fragment through an entity handle exclude chunks reading that fragment type"
			, Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
		// indirect access is declared per query
		AITEST_FALSE("The execute functions stay concurrent", Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FQueueContention_ControlIndirectWriteVsDirectRead
	, "System.Mass.ProcessingQueue.Contention.Control.IndirectWriteVsDirectRead");

} // namespace FMassProcessingQueueContentionTest

#endif // WITH_MASSENTITY_DEBUG
