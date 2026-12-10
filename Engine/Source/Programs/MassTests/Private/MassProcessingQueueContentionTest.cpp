// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ProcessingQueue.h"

#include "TestHarness.h"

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
namespace UE::Mass::LLT::ProcessingQueueContention
{

/** Two processors, each with a single query, in a queue of their own. */
struct FProcessorPair
{
	using FConfigureQuery = TFunctionRef<void(FMassEntityQuery& Query)>;

	FProcessorPair(const TSharedPtr<FMassEntityManager>& EntityManager, FConfigureQuery ConfigureQueryA, FConfigureQuery ConfigureQueryB)
	{
		ProcessorA = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
		ProcessorA->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		ProcessorA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::None, EMassFragmentPresence::None);
		ConfigureQueryA(ProcessorA->EntityQuery);

		ProcessorB = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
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
	UMassLLTProcessorBase* ProcessorA = nullptr;
	UMassLLTProcessorBase* ProcessorB = nullptr;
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
		ProcessorA = NewTestProcessor<UMassLLTProcessor_TwoQueries>(EntityManager);
		ProcessorA->SetAggregateRequirements(bAggregateRequirements);
		for (FMassEntityQuery* Query : { &ProcessorA->EntityQuery, &ProcessorA->SecondQuery })
		{
			Query->AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			Query->AddRequirement<FTestFragment_Int>(EMassFragmentAccess::None, EMassFragmentPresence::None);
		}
		WriteShared<FTestSharedFragment_Float>(ProcessorA->EntityQuery);

		ProcessorB = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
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
	UMassLLTProcessor_TwoQueries* ProcessorA = nullptr;
	UMassLLTProcessorBase* ProcessorB = nullptr;
};

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::SharedFragment::ReaderVsWriter"
	, "[Mass][ProcessingQueue][Contention][Debug]")
{
	const FProcessorPair Pair(EntityManager, &ReadShared<FTestSharedFragment_Float>, &WriteShared<FTestSharedFragment_Float>);

	INFO("Chunks reading a mutable shared fragment type are expected to exclude chunks writing it, whatever the archetypes");
	CHECK(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::SharedFragment::WriterVsWriter"
	, "[Mass][ProcessingQueue][Contention][Debug]")
{
	const FProcessorPair Pair(EntityManager, &WriteShared<FTestSharedFragment_Float>, &WriteShared<FTestSharedFragment_Float>);

	INFO("Chunks writing a mutable shared fragment type are expected to exclude other chunks writing it, whatever the archetypes");
	CHECK(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::SharedFragment::ReaderVsReader"
	, "[Mass][ProcessingQueue][Contention][Debug]")
{
	const FProcessorPair Pair(EntityManager, &ReadShared<FTestSharedFragment_Float>, &ReadShared<FTestSharedFragment_Float>);

	INFO("Readers of one mutable shared fragment type are expected to stay concurrent");
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::ExecuteFunction));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::SharedFragment::WritersOfDifferentTypes"
	, "[Mass][ProcessingQueue][Contention][Debug]")
{
	const FProcessorPair Pair(EntityManager, &WriteShared<FTestSharedFragment_Float>, &WriteShared<FTestSharedFragment_Array>);

	INFO("Writers of two different mutable shared fragment types are expected to stay concurrent");
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::ExecuteFunction));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::SharedFragment::ConstSharedReaders"
	, "[Mass][ProcessingQueue][Contention][Debug]")
{
	auto ReadConstShared = [](FMassEntityQuery& Query)
		{
			Query.AddConstSharedRequirement<FTestConstSharedFragment_Int>();
		};
	const FProcessorPair Pair(EntityManager, ReadConstShared, ReadConstShared);

	INFO("A const shared fragment can only be read, so its users are expected to stay concurrent");
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::ExecuteFunction));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
}

// A processor's execute function can touch the shared fragment values its queries declare outside of any query,
// so it takes part in the exclusion the same way the query's chunks do.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::SharedFragment::ExecuteFunction"
	, "[Mass][ProcessingQueue][Contention][Debug]")
{
	const FProcessorPair Pair(EntityManager, &WriteShared<FTestSharedFragment_Float>, &ReadShared<FTestSharedFragment_Float>);

	INFO("The writer's execute function is expected to exclude the reader's chunks");
	CHECK(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
	INFO("The reader's execute function is expected to exclude the writer's chunks");
	CHECK(Pair.AreExclusiveReversed(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
	INFO("The writer's execute function is expected to exclude the reader's execute function");
	CHECK(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
}

// With bAggregateRequirements set every query of a processor takes on the access all of the processor's queries declare,
// so a query with no shared fragment requirement inherits the shared fragment write of its sibling.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::SharedFragment::AggregatedRequirements"
	, "[Mass][ProcessingQueue][Contention][Debug]")
{
	{
		const FTwoQueryWriterVsReader Aggregated(EntityManager, /*bAggregateRequirements=*/true);

		INFO("With aggregation, chunks of the writer's query declaring no shared fragment are expected to exclude the reader's chunks");
		CHECK(Aggregated.ExcludesReaderChunks(FTwoQueryWriterVsReader::PlainQuery));
		INFO("With aggregation, chunks of the query writing the shared fragment are expected to exclude the reader's chunks");
		CHECK(Aggregated.ExcludesReaderChunks(FTwoQueryWriterVsReader::WritingQuery));
	}
	{
		const FTwoQueryWriterVsReader Separate(EntityManager, /*bAggregateRequirements=*/false);

		INFO("Without aggregation, chunks of the writer's query declaring no shared fragment are expected to stay concurrent"
			<< " with the reader's chunks");
		CHECK_FALSE(Separate.ExcludesReaderChunks(FTwoQueryWriterVsReader::PlainQuery));
		INFO("Without aggregation, chunks of the query writing the shared fragment are expected to still exclude the reader's chunks");
		CHECK(Separate.ExcludesReaderChunks(FTwoQueryWriterVsReader::WritingQuery));
	}
}

//-----------------------------------------------------------------------------
// Controls: the answers above mean something only if the seam tells the two outcomes apart on rules that have nothing to do with shared fragments.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::Control::UnrelatedRequirements"
	, "[Mass][ProcessingQueue][Contention][Debug]")
{
	const FProcessorPair Pair(EntityManager, &NoExtraRequirements, &NoExtraRequirements);

	INFO("Processors with nothing in common are expected to stay concurrent");
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::Chunks));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::ExecuteFunction));
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));

	INFO("A query index the processor doesn't own is expected to name no contender");
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::UnownedQuery, FProcessorPair::Chunks));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingQueue::Contention::Control::IndirectWriteVsDirectRead"
	, "[Mass][ProcessingQueue][Contention][Debug]")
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

	INFO("Chunks writing a fragment through an entity handle are expected to exclude chunks reading that fragment type");
	CHECK(Pair.AreExclusive(FProcessorPair::Chunks, FProcessorPair::Chunks));
	INFO("Indirect access is declared per query, so the execute functions are expected to stay concurrent");
	CHECK_FALSE(Pair.AreExclusive(FProcessorPair::ExecuteFunction, FProcessorPair::ExecuteFunction));
}

} // namespace UE::Mass::LLT::ProcessingQueueContention

#endif // WITH_MASSENTITY_DEBUG
