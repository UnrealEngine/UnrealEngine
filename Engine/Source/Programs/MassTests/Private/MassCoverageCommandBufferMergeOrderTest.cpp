// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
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

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

// Pins FAccumulatingCommandBufferPool::DrainTo's merge order: ascending producer key regardless of hand-over order,
// with unkeyed (default-key) buffers merging last. The commands are all of one operation type,
// so the flush's stable per-group sort replays them in merge order and the witness sequence exposes that order.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::AccumulatingPoolDrainMergeOrder", "[Mass][Coverage][CommandBuffer]")
{
	// REQUIRE rather than CHECK: the drain below dereferences EntityManager
	REQUIRE(EntityManager);

	FAccumulatingCommandBufferPool Pool;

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

	INFO("Commands replay in ascending producer-key order, unkeyed buffer last");
	CHECK(*OrderWitness == 213);
}

// The stable half of DrainTo's contract, which the ordering test above cannot see because its keys are all distinct:
// buffers sharing a key keep hand-over order - the production-dominant case, since a processor and every chunk it
// spawns hand over under one key.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::AccumulatingPoolDrainMergeStability", "[Mass][Coverage][CommandBuffer]")
{
	// REQUIRE rather than CHECK: the drain below dereferences EntityManager
	REQUIRE(EntityManager);

	FAccumulatingCommandBufferPool Pool;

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

	INFO("Buffers sharing a producer key replay in hand-over order");
	CHECK(*OrderWitness == 123);
}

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
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::ProcessingQueueMergeOrderFollowsListOrder"
	, "[Mass][Coverage][CommandBuffer]")
{
	// REQUIRE rather than CHECK: the processors and the queue below dereference EntityManager
	REQUIRE(EntityManager);
	using namespace QueueMergeOrder;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, 1, Entities);

	const TSharedRef<FState> State = MakeShared<FState>();
	bool bGateOpenedForA = false;

	UMassLLTProcessor_A* ProcessorA = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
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

	UMassLLTProcessor_B* ProcessorB = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
	ProcessorB->EntityQuery.RequireMutatingWorldAccess();
	ProcessorB->ExecutionFunction = [State](FMassEntityManager&, FMassExecutionContext& Context)
	{
		PushWitness(Context, State, 3);
	};

	UMassLLTProcessor_C* ProcessorC = NewTestProcessor<UMassLLTProcessor_C>(EntityManager);
	ProcessorC->EntityQuery.RequireMutatingWorldAccess();
	ProcessorC->GetMutableExecutionOrder().ExecuteAfter.Add(UMassLLTProcessor_B::StaticClass()->GetFName());
	ProcessorC->ExecutionFunction = [State](FMassEntityManager&, FMassExecutionContext&)
	{
		State->bGateOpen.store(true);
	};

	FProcessingQueue Queue;
	Queue.AddProcessor(ProcessorA);
	Queue.AddProcessor(ProcessorB);
	Queue.AddProcessor(ProcessorC);
	Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

	INFO("A was held until after B handed its buffer over");
	CHECK(bGateOpenedForA);
	INFO("A's chunk and own commands replay before B's, in hand-over order");
	CHECK(State->OrderWitness == 123);
}
#endif // MASS_DO_PARALLEL

// A dependent's commands replay after its prerequisite's even when the dependent is listed first, because the merge key is
// the processor's rank in dependency order rather than its list position.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::ProcessingQueueMergeOrderFollowsDependencies"
	, "[Mass][Coverage][CommandBuffer]")
{
	// REQUIRE rather than CHECK: the processors and the queue below dereference EntityManager
	REQUIRE(EntityManager);
	using namespace QueueMergeOrder;

	const TSharedRef<FState> State = MakeShared<FState>();

	UMassLLTProcessor_B* ProcessorB = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
	ProcessorB->GetMutableExecutionOrder().ExecuteAfter.Add(UMassLLTProcessor_A::StaticClass()->GetFName());
	ProcessorB->ExecutionFunction = [State](FMassEntityManager&, FMassExecutionContext& Context)
	{
		PushWitness(Context, State, 2);
	};

	UMassLLTProcessor_A* ProcessorA = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	ProcessorA->ExecutionFunction = [State](FMassEntityManager&, FMassExecutionContext& Context)
	{
		PushWitness(Context, State, 1);
	};

	FProcessingQueue Queue;
	Queue.AddProcessor(ProcessorB);
	Queue.AddProcessor(ProcessorA);
	Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

	INFO("The prerequisite's commands replay before the dependent's");
	CHECK(State->OrderWitness == 12);
}

// Processors executed one at a time run in merge-rank order, so a command carrying a value its processor observed replays
// after the same-operation-group commands of every processor that executed before it.
// Four unordered processors: each records its execution, bumps a shared counter and defers a command carrying the bumped value.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::ProcessingQueueInlineExecutionFollowsMergeRank"
	, "[Mass][Coverage][CommandBuffer]")
{
	// REQUIRE rather than CHECK: the processors and the queue below dereference EntityManager
	REQUIRE(EntityManager);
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

	UMassLLTProcessor_A* ProcessorA = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	ProcessorA->ExecutionFunction = MakeExecutionFunction(1);
	UMassLLTProcessor_B* ProcessorB = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
	ProcessorB->ExecutionFunction = MakeExecutionFunction(2);
	UMassLLTProcessor_C* ProcessorC = NewTestProcessor<UMassLLTProcessor_C>(EntityManager);
	ProcessorC->ExecutionFunction = MakeExecutionFunction(3);
	UMassLLTProcessor_D* ProcessorD = NewTestProcessor<UMassLLTProcessor_D>(EntityManager);
	ProcessorD->ExecutionFunction = MakeExecutionFunction(4);

	FProcessingQueue Queue;
	Queue.SetRunInline(true);
	Queue.AddProcessor(ProcessorA);
	Queue.AddProcessor(ProcessorB);
	Queue.AddProcessor(ProcessorC);
	Queue.AddProcessor(ProcessorD);
	Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

	INFO("Unordered processors execute in list order, which is their merge rank");
	CHECK(InlineState->ExecutionWitness == 1234);
	INFO("Their commands replay in the order they executed");
	CHECK(State->OrderWitness == 1234);
	INFO("The command of the processor that executed last replays last");
	CHECK(InlineState->LastReplayedCounter == 4);
}

#if MASS_DO_PARALLEL
// The inline runner keeps merge-rank order across thread requirements:
// a processor free to run on any thread, listed before one that requires the game thread, executes first.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::ProcessingQueueInlineExecutionIgnoresThreadRequirement"
	, "[Mass][Coverage][CommandBuffer]")
{
	// REQUIRE rather than CHECK: the processors and the queue below dereference EntityManager
	REQUIRE(EntityManager);
	using namespace QueueMergeOrder;

	const TSharedRef<FState> State = MakeShared<FState>();
	int32 ExecutionWitness = 0;

	UMassLLTProcessor_A* ProcessorA = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	ProcessorA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcessorA->ExecutionFunction = [State, &ExecutionWitness](FMassEntityManager&, FMassExecutionContext& Context)
	{
		ExecutionWitness = ExecutionWitness * 10 + 1;
		PushWitness(Context, State, 1);
	};

	UMassLLTProcessor_B* ProcessorB = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
	ProcessorB->EntityQuery.RequireMutatingWorldAccess();
	ProcessorB->ExecutionFunction = [State, &ExecutionWitness](FMassEntityManager&, FMassExecutionContext& Context)
	{
		ExecutionWitness = ExecutionWitness * 10 + 2;
		PushWitness(Context, State, 2);
	};

	// the queue takes the thread requirement from the processor and from its queries
	CHECK_FALSE(ProcessorA->DoesRequireGameThreadExecution());
	CHECK_FALSE(ProcessorA->EntityQuery.DoesRequireGameThreadExecution());
	CHECK(ProcessorB->EntityQuery.DoesRequireGameThreadExecution());

	FProcessingQueue Queue;
	Queue.SetRunInline(true);
	Queue.AddProcessor(ProcessorA);
	Queue.AddProcessor(ProcessorB);
	Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

	INFO("The any-thread processor executes before the game-thread one listed after it");
	CHECK(ExecutionWitness == 12);
	INFO("Their commands replay in the order they executed");
	CHECK(State->OrderWitness == 12);
}

// The inline runner keeps merge-rank order across the main thread's critical path:
// A is on it as the prerequisite of game-thread C, B is not, and B still executes between them, where it is listed.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::ProcessingQueueInlineExecutionIgnoresCriticalPath"
	, "[Mass][Coverage][CommandBuffer]")
{
	// REQUIRE rather than CHECK: the processors and the queue below dereference EntityManager
	REQUIRE(EntityManager);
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

	UMassLLTProcessor_A* ProcessorA = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	ProcessorA->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcessorA->ExecutionFunction = MakeExecutionFunction(1);

	UMassLLTProcessor_B* ProcessorB = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
	ProcessorB->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	ProcessorB->ExecutionFunction = MakeExecutionFunction(2);

	UMassLLTProcessor_C* ProcessorC = NewTestProcessor<UMassLLTProcessor_C>(EntityManager);
	ProcessorC->EntityQuery.RequireMutatingWorldAccess();
	ProcessorC->GetMutableExecutionOrder().ExecuteAfter.Add(UMassLLTProcessor_A::StaticClass()->GetFName());
	ProcessorC->ExecutionFunction = MakeExecutionFunction(3);

	// the queue takes the thread requirement from the processor and from its queries
	CHECK_FALSE(ProcessorA->DoesRequireGameThreadExecution());
	CHECK_FALSE(ProcessorA->EntityQuery.DoesRequireGameThreadExecution());
	CHECK_FALSE(ProcessorB->DoesRequireGameThreadExecution());
	CHECK_FALSE(ProcessorB->EntityQuery.DoesRequireGameThreadExecution());
	CHECK(ProcessorC->EntityQuery.DoesRequireGameThreadExecution());

	FProcessingQueue Queue;
	Queue.SetRunInline(true);
	Queue.AddProcessor(ProcessorA);
	Queue.AddProcessor(ProcessorB);
	Queue.AddProcessor(ProcessorC);
	Queue.Execute(FMassProcessingContext(*EntityManager), ENamedThreads::GameThread);

	INFO("The processor off the critical path executes where it is listed, between the critical one and its game-thread dependent");
	CHECK(ExecutionWitness == 123);
	INFO("Their commands replay in the order they executed");
	CHECK(State->OrderWitness == 123);
}
#endif // MASS_DO_PARALLEL

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
