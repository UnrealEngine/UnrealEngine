// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/EntityManager.h"
#include "MassEntityTestTypes.h"
#include "Mass/CommandBuffer.h"
#include "Mass/CommandBufferPool.h"
#include "Mass/Commands.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ProcessingContext.h"
#include "Mass/ProcessingQueue.h"
#include "Mass/ProcessingTypes.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include <atomic>

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::Coverage
{

// Pins FAccumulatingCommandBufferPool::DrainTo's merge order: ascending producer key regardless of hand-over order,
// with unkeyed (default-key) buffers merging last. The commands are all of one operation type,
// so the flush's stable per-group sort replays them in merge order and the witness sequence exposes that order.
struct FAccumulatingPool_DrainMergeOrder : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UE::Mass::FAccumulatingCommandBufferPool Pool;

		// shared rather than a stack local because the commands outlive this scope
		// each command appends a decimal digit, so the final value encodes the full replay sequence
		const TSharedPtr<int32> OrderWitness = MakeShared<int32>(0);
		auto MakeKeyedBuffer = [&Pool, &OrderWitness](const int32 BufferId)
		{
			TSharedPtr<FMassCommandBuffer> CommandBuffer = Pool.Acquire();
			CommandBuffer->PushCommand<FMassDeferredSetCommand>([OrderWitness, BufferId](FMassEntityManager&)
				{
					*OrderWitness = *OrderWitness * 10 + BufferId;
				});
			return CommandBuffer;
		};

		// hand-over order (unkeyed, 5, 1) descends on every adjacent pair, so moving only the smallest key to the front yields 231
		Pool.AddToPendingMerge(MakeKeyedBuffer(3));
		Pool.AddToPendingMerge(MakeKeyedBuffer(1), /*InProducerSortKey=*/5);
		Pool.AddToPendingMerge(MakeKeyedBuffer(2), /*InProducerSortKey=*/1);

		Pool.DrainTo(EntityManager->Defer());
		EntityManager->FlushCommands();

		AITEST_EQUAL("Commands replay in ascending producer-key order, unkeyed buffer last", *OrderWitness, 213);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAccumulatingPool_DrainMergeOrder, "System.Mass.Coverage.CommandBuffer.AccumulatingPoolDrainMergeOrder");

// The stable half of DrainTo's contract, which the ordering test above cannot see because its keys are all distinct:
// buffers sharing a key keep hand-over order - the production-dominant case, since a processor and every chunk it
// spawns hand over under one key.
struct FAccumulatingPool_DrainMergeStability : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UE::Mass::FAccumulatingCommandBufferPool Pool;

		const TSharedPtr<int32> OrderWitness = MakeShared<int32>(0);
		auto MakeKeyedBuffer = [&Pool, &OrderWitness](const int32 BufferId)
		{
			TSharedPtr<FMassCommandBuffer> CommandBuffer = Pool.Acquire();
			CommandBuffer->PushCommand<FMassDeferredSetCommand>([OrderWitness, BufferId](FMassEntityManager&)
				{
					*OrderWitness = *OrderWitness * 10 + BufferId;
				});
			return CommandBuffer;
		};

		// the two key-7 buffers hand over in the order 2 then 3, straddling a lower-keyed buffer the sort has to move
		// ahead of both; only a stable sort guarantees 2 stays ahead of 3
		Pool.AddToPendingMerge(MakeKeyedBuffer(2), /*InProducerSortKey=*/7);
		Pool.AddToPendingMerge(MakeKeyedBuffer(1), /*InProducerSortKey=*/4);
		Pool.AddToPendingMerge(MakeKeyedBuffer(3), /*InProducerSortKey=*/7);

		Pool.DrainTo(EntityManager->Defer());
		EntityManager->FlushCommands();

		AITEST_EQUAL("Buffers sharing a producer key replay in hand-over order", *OrderWitness, 123);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAccumulatingPool_DrainMergeStability, "System.Mass.Coverage.CommandBuffer.AccumulatingPoolDrainMergeStability");

namespace QueueMergeOrder
{
	struct FState
	{
		std::atomic<bool> bGateOpen = false;
		// each replayed command appends a decimal digit, so the final value encodes the full replay sequence
		int32 OrderWitness = 0;
	};

	void PushWitness(FMassExecutionContext& Context, const TSharedRef<FState>& State, const int32 Digit)
	{
		// the state is shared rather than captured by reference because the commands outlive the processor's execution
		Context.Defer().PushCommand<FMassDeferredSetCommand>([State, Digit](FMassEntityManager&)
			{
				State->OrderWitness = State->OrderWitness * 10 + Digit;
			});
	}

	/** Bounded, so a run where the gate never opens fails the precondition check instead of hanging. */
	bool WaitForGate(const FState& State)
	{
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (State.bGateOpen.load() == false)
		{
			if (FPlatformTime::Seconds() > Deadline)
			{
				return false;
			}
			FPlatformProcess::Yield();
		}
		return true;
	}
} // namespace QueueMergeOrder

#if MASS_DO_PARALLEL
// Pins the processing queue's merge keys end to end: independent processors' commands replay in list order even when the
// later-listed one hands its buffer over first.
// B is listed second but runs first, on the game thread; A runs on a worker and is held until C starts, and C executes after B,
// so B's buffer is parked before either of A's. A defers once from a parallel chunk and once from its own context, so the
// chunk and processor hand-over keys are both under test, and their equal key keeps their hand-over order.
struct FProcessingQueue_MergeOrderFollowsListOrder : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		using namespace QueueMergeOrder;

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(IntsArchetype, 1, Entities);

		const TSharedRef<FState> State = MakeShared<FState>();
		bool bGateOpenedForA = false;

		UMassTestProcessor_A* ProcessorA = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		ProcessorA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcessorA->ExecutionFunction = [ProcessorA, State, &bGateOpenedForA](FMassEntityManager&, FMassExecutionContext& Context)
		{
			bGateOpenedForA = WaitForGate(*State);
			const FMassExecuteFunction ChunkFunction = [State](FMassExecutionContext& ChunkContext)
			{
				PushWitness(ChunkContext, State, 1);
			};
			ProcessorA->EntityQuery.ParallelForEachEntityChunk(Context, ChunkFunction, FMassEntityQuery::EParallelExecutionFlags::Force);
			PushWitness(Context, State, 2);
		};

		UMassTestProcessor_B* ProcessorB = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		ProcessorB->EntityQuery.RequireMutatingWorldAccess();
		ProcessorB->ExecutionFunction = [State](FMassEntityManager&, FMassExecutionContext& Context)
		{
			PushWitness(Context, State, 3);
		};

		UMassTestProcessor_C* ProcessorC = NewTestProcessor<UMassTestProcessor_C>(EntityManager);
		ProcessorC->EntityQuery.RequireMutatingWorldAccess();
		ProcessorC->GetMutableExecutionOrder().ExecuteAfter.Add(UMassTestProcessor_B::StaticClass()->GetFName());
		ProcessorC->ExecutionFunction = [State](FMassEntityManager&, FMassExecutionContext&)
		{
			State->bGateOpen.store(true);
		};

		UE::Mass::FProcessingQueue Queue;
		Queue.AddProcessor(ProcessorA);
		Queue.AddProcessor(ProcessorB);
		Queue.AddProcessor(ProcessorC);
		Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

		AITEST_TRUE("A was held until after B handed its buffer over", bGateOpenedForA);
		AITEST_EQUAL("A's chunk and own commands replay before B's, in hand-over order", State->OrderWitness, 123);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FProcessingQueue_MergeOrderFollowsListOrder
	, "System.Mass.Coverage.CommandBuffer.ProcessingQueueMergeOrderFollowsListOrder");
#endif // MASS_DO_PARALLEL

// A dependent's commands replay after its prerequisite's even when the dependent is listed first, because the merge key is
// the processor's rank in dependency order rather than its list position.
struct FProcessingQueue_MergeOrderFollowsDependencies : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		using namespace QueueMergeOrder;

		const TSharedRef<FState> State = MakeShared<FState>();

		UMassTestProcessor_B* ProcessorB = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		ProcessorB->GetMutableExecutionOrder().ExecuteAfter.Add(UMassTestProcessor_A::StaticClass()->GetFName());
		ProcessorB->ExecutionFunction = [State](FMassEntityManager&, FMassExecutionContext& Context)
		{
			PushWitness(Context, State, 2);
		};

		UMassTestProcessor_A* ProcessorA = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		ProcessorA->ExecutionFunction = [State](FMassEntityManager&, FMassExecutionContext& Context)
		{
			PushWitness(Context, State, 1);
		};

		UE::Mass::FProcessingQueue Queue;
		Queue.AddProcessor(ProcessorB);
		Queue.AddProcessor(ProcessorA);
		Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

		AITEST_EQUAL("The prerequisite's commands replay before the dependent's", State->OrderWitness, 12);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FProcessingQueue_MergeOrderFollowsDependencies
	, "System.Mass.Coverage.CommandBuffer.ProcessingQueueMergeOrderFollowsDependencies");

// Processors executed one at a time run in merge-rank order, so a command carrying a value its processor observed replays
// after the same-operation-group commands of every processor that executed before it.
// Four unordered processors: each records its execution, bumps a shared counter and defers a command carrying the bumped value.
struct FProcessingQueue_InlineExecutionFollowsMergeRank : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		using namespace QueueMergeOrder;

		struct FInlineState
		{
			int32 ExecutionWitness = 0;
			int32 Counter = 0;
			int32 LastReplayedCounter = 0;
		};
		const TSharedRef<FState> State = MakeShared<FState>();
		const TSharedRef<FInlineState> InlineState = MakeShared<FInlineState>();

		auto MakeExecutionFunction = [State, InlineState](const int32 Digit)
		{
			return [State, InlineState, Digit](FMassEntityManager&, FMassExecutionContext& Context)
			{
				InlineState->ExecutionWitness = InlineState->ExecutionWitness * 10 + Digit;
				const int32 ObservedCounter = ++InlineState->Counter;
				PushWitness(Context, State, Digit);
				Context.Defer().PushCommand<FMassDeferredSetCommand>([InlineState, ObservedCounter](FMassEntityManager&)
					{
						InlineState->LastReplayedCounter = ObservedCounter;
					});
			};
		};

		UMassTestProcessor_A* ProcessorA = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		ProcessorA->ExecutionFunction = MakeExecutionFunction(1);
		UMassTestProcessor_B* ProcessorB = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		ProcessorB->ExecutionFunction = MakeExecutionFunction(2);
		UMassTestProcessor_C* ProcessorC = NewTestProcessor<UMassTestProcessor_C>(EntityManager);
		ProcessorC->ExecutionFunction = MakeExecutionFunction(3);
		UMassTestProcessor_D* ProcessorD = NewTestProcessor<UMassTestProcessor_D>(EntityManager);
		ProcessorD->ExecutionFunction = MakeExecutionFunction(4);

		UE::Mass::FProcessingQueue Queue;
		Queue.SetRunInline(true);
		Queue.AddProcessor(ProcessorA);
		Queue.AddProcessor(ProcessorB);
		Queue.AddProcessor(ProcessorC);
		Queue.AddProcessor(ProcessorD);
		Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

		AITEST_EQUAL("Unordered processors execute in list order, which is their merge rank", InlineState->ExecutionWitness, 1234);
		AITEST_EQUAL("Their commands replay in the order they executed", State->OrderWitness, 1234);
		AITEST_EQUAL("The command of the processor that executed last replays last", InlineState->LastReplayedCounter, 4);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FProcessingQueue_InlineExecutionFollowsMergeRank
	, "System.Mass.Coverage.CommandBuffer.ProcessingQueueInlineExecutionFollowsMergeRank");

#if MASS_DO_PARALLEL
// The inline runner keeps merge-rank order across thread requirements:
// a processor free to run on any thread, listed before one that requires the game thread, executes first.
struct FProcessingQueue_InlineExecutionIgnoresThreadRequirement : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		using namespace QueueMergeOrder;

		const TSharedRef<FState> State = MakeShared<FState>();
		int32 ExecutionWitness = 0;

		UMassTestProcessor_A* ProcessorA = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		ProcessorA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcessorA->ExecutionFunction = [State, &ExecutionWitness](FMassEntityManager&, FMassExecutionContext& Context)
		{
			ExecutionWitness = ExecutionWitness * 10 + 1;
			PushWitness(Context, State, 1);
		};

		UMassTestProcessor_B* ProcessorB = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		ProcessorB->EntityQuery.RequireMutatingWorldAccess();
		ProcessorB->ExecutionFunction = [State, &ExecutionWitness](FMassEntityManager&, FMassExecutionContext& Context)
		{
			ExecutionWitness = ExecutionWitness * 10 + 2;
			PushWitness(Context, State, 2);
		};

		// the queue takes the thread requirement from the processor and from its queries
		AITEST_FALSE("A runs on any thread", ProcessorA->DoesRequireGameThreadExecution());
		AITEST_FALSE("A's query runs on any thread", ProcessorA->EntityQuery.DoesRequireGameThreadExecution());
		AITEST_TRUE("B's query requires the game thread", ProcessorB->EntityQuery.DoesRequireGameThreadExecution());

		UE::Mass::FProcessingQueue Queue;
		Queue.SetRunInline(true);
		Queue.AddProcessor(ProcessorA);
		Queue.AddProcessor(ProcessorB);
		Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

		AITEST_EQUAL("The any-thread processor executes before the game-thread one listed after it", ExecutionWitness, 12);
		AITEST_EQUAL("Their commands replay in the order they executed", State->OrderWitness, 12);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FProcessingQueue_InlineExecutionIgnoresThreadRequirement
	, "System.Mass.Coverage.CommandBuffer.ProcessingQueueInlineExecutionIgnoresThreadRequirement");

// The inline runner keeps merge-rank order across the main thread's critical path:
// A is on it as the prerequisite of game-thread C, B is not, and B still executes between them, where it is listed.
struct FProcessingQueue_InlineExecutionIgnoresCriticalPath : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		using namespace QueueMergeOrder;

		const TSharedRef<FState> State = MakeShared<FState>();
		int32 ExecutionWitness = 0;
		auto MakeExecutionFunction = [State, &ExecutionWitness](const int32 Digit)
		{
			return [State, &ExecutionWitness, Digit](FMassEntityManager&, FMassExecutionContext& Context)
			{
				ExecutionWitness = ExecutionWitness * 10 + Digit;
				PushWitness(Context, State, Digit);
			};
		};

		UMassTestProcessor_A* ProcessorA = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		ProcessorA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcessorA->ExecutionFunction = MakeExecutionFunction(1);

		UMassTestProcessor_B* ProcessorB = NewTestProcessor<UMassTestProcessor_B>(EntityManager);
		ProcessorB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ProcessorB->ExecutionFunction = MakeExecutionFunction(2);

		UMassTestProcessor_C* ProcessorC = NewTestProcessor<UMassTestProcessor_C>(EntityManager);
		ProcessorC->EntityQuery.RequireMutatingWorldAccess();
		ProcessorC->GetMutableExecutionOrder().ExecuteAfter.Add(UMassTestProcessor_A::StaticClass()->GetFName());
		ProcessorC->ExecutionFunction = MakeExecutionFunction(3);

		// the queue takes the thread requirement from the processor and from its queries
		AITEST_FALSE("A runs on any thread", ProcessorA->DoesRequireGameThreadExecution());
		AITEST_FALSE("A's query runs on any thread", ProcessorA->EntityQuery.DoesRequireGameThreadExecution());
		AITEST_FALSE("B runs on any thread", ProcessorB->DoesRequireGameThreadExecution());
		AITEST_FALSE("B's query runs on any thread", ProcessorB->EntityQuery.DoesRequireGameThreadExecution());
		AITEST_TRUE("C's query requires the game thread", ProcessorC->EntityQuery.DoesRequireGameThreadExecution());

		UE::Mass::FProcessingQueue Queue;
		Queue.SetRunInline(true);
		Queue.AddProcessor(ProcessorA);
		Queue.AddProcessor(ProcessorB);
		Queue.AddProcessor(ProcessorC);
		Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

		AITEST_EQUAL("The processor off the critical path executes where it is listed, between the critical one and its game-thread dependent"
			, ExecutionWitness, 123);
		AITEST_EQUAL("Their commands replay in the order they executed", State->OrderWitness, 123);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FProcessingQueue_InlineExecutionIgnoresCriticalPath
	, "System.Mass.Coverage.CommandBuffer.ProcessingQueueInlineExecutionIgnoresCriticalPath");
#endif // MASS_DO_PARALLEL

} // namespace UE::Mass::Test::Coverage

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
