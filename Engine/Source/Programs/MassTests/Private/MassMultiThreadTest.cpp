// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ProcessingContext.h"
#include "Mass/Executor.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

template<typename T>
static FName GetProcessorName()
{
	return T::StaticClass()->GetFName();
}

//----------------------------------------------------------------------//
// Multithreading.Trivial - single processor, TaskGraph-based parallel exec
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Multithreading::Trivial", "[Mass][Multithreading]")
{
	const int32 NumToCreate = 200;
	int32 NumProcessed = 0;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, NumToCreate, Entities);

	TArray<UMassLLTProcessorBase*> Processors;
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		Proc->ForEachEntityChunkExecutionFunction = [&NumProcessed](FMassExecutionContext& Context)
		{
			NumProcessed += Context.GetNumEntities();
		};
	}

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	CompositeProcessor->SetGroupName(TEXT("Test"));
	CompositeProcessor->SetProcessors(MakeArrayView<UMassProcessor*>((UMassProcessor**)Processors.GetData(), Processors.Num()));

	FMassProcessingContext Context(*EntityManager);
	FGraphEventRef FinishEvent = UE::Mass::Executor::TriggerParallelTasks(*CompositeProcessor, MoveTemp(Context), []() {});
	FinishEvent->Wait();

	INFO("Expected to process all the created entities.");
	CHECK(NumToCreate == NumProcessed);
}

//----------------------------------------------------------------------//
// Multithreading.Basic - 3 processors with ordering dependencies,
// verify data flows correctly through the pipeline.
// A sets Int=index, B sets Float=Int*Int, C sets Int=Float+Int
// Expected: Int = i*i + i
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Multithreading::Basic", "[Mass][Multithreading]")
{
	const int32 NumToCreate = 200;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsIntsArchetype, NumToCreate, Entities);

	TArray<UMassLLTProcessorBase*> Processors;

	// Processor C: reads Float + reads/writes Int; executes after B
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_C>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_B>());
		Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
		{
			const TArrayView<FTestFragment_Int> IntsList = Context.GetMutableFragmentView<FTestFragment_Int>();
			const TConstArrayView<FTestFragment_Float> FloatsList = Context.GetFragmentView<FTestFragment_Float>();
			for (int32 EntityIndex = 0; EntityIndex < Context.GetNumEntities(); ++EntityIndex)
			{
				IntsList[EntityIndex].Value = static_cast<int32>(FloatsList[EntityIndex].Value) + IntsList[EntityIndex].Value;
			}
		};
	}

	// Processor B: reads Int, writes Float; executes after A
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_B>(EntityManager));
		Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassLLTProcessor_A>());
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
		Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
		{
			const TConstArrayView<FTestFragment_Int> IntsList = Context.GetFragmentView<FTestFragment_Int>();
			const TArrayView<FTestFragment_Float> FloatsList = Context.GetMutableFragmentView<FTestFragment_Float>();
			for (int32 EntityIndex = 0; EntityIndex < Context.GetNumEntities(); ++EntityIndex)
			{
				FloatsList[EntityIndex].Value = static_cast<float>(IntsList[EntityIndex].Value * IntsList[EntityIndex].Value);
			}
		};
	}

	// Processor A: writes Int = index
	{
		UMassLLTProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassLLTProcessor_A>(EntityManager));
		Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
		Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
		{
			int32 Index = 0;
			const TArrayView<FTestFragment_Int> IntsList = Context.GetMutableFragmentView<FTestFragment_Int>();
			for (int32 EntityIndex = 0; EntityIndex < Context.GetNumEntities(); ++EntityIndex)
			{
				IntsList[EntityIndex].Value = Index++;
			}
		};
	}

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	CompositeProcessor->SetGroupName(TEXT("Test"));
	CompositeProcessor->SetProcessors(MakeArrayView<UMassProcessor*>((UMassProcessor**)Processors.GetData(), Processors.Num()));

	FMassProcessingContext ProcessingContext(*EntityManager);
	FGraphEventRef FinishEvent = UE::Mass::Executor::TriggerParallelTasks(*CompositeProcessor, MoveTemp(ProcessingContext), []() {});
	FinishEvent->Wait();

	for (int32 EntityIndex = 0; EntityIndex < Entities.Num(); ++EntityIndex)
	{
		FMassEntityView View(FloatsIntsArchetype, Entities[EntityIndex]);
		INFO("Should have predicted values");
		CHECK(View.GetFragmentData<FTestFragment_Int>().Value == EntityIndex * EntityIndex + EntityIndex);
	}
}

//----------------------------------------------------------------------//
// Multithreading.DeferredCommands - commands deferred by processors running
// through the task-graph dispatch path (FMassProcessorTask::DoTask) survive
// and get flushed by the parallel executor's completion task; in
// WITH_MASSENTITY_DEBUG builds, starting from an asserted-empty pool, also
// verifies the task's command buffer was handed back to the entity manager's
// pool.
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Multithreading::DeferredCommands", "[Mass][Multithreading]")
{
	const int32 NumToCreate = 200;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumToCreate, Entities);
	INFO("All requested entities have been created");
	CHECK(Entities.Num() == NumToCreate);

#if WITH_MASSENTITY_DEBUG
	// the pool-population conclusion after the dispatch needs an empty starting pool to be meaningful, so
	// verify the baseline rather than assuming it; REQUIRE since the conclusion builds on it
	INFO("Pool starts out empty in this fixture");
	REQUIRE(EntityManager->GetCommandBufferPool().DebugGetPooledBufferCount() == 0);
#endif // WITH_MASSENTITY_DEBUG

	TArray<UMassProcessor*> Processors;
	{
		UMassLLTProcessorBase* Proc = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
		Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
		{
			for (int32 EntityIndex = 0; EntityIndex < Context.GetNumEntities(); ++EntityIndex)
			{
				Context.Defer().AddFragment<FTestFragment_Int>(Context.GetEntity(EntityIndex));
			}
		};
		Processors.Add(Proc);
	}

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	CompositeProcessor->SetGroupName(TEXT("Test"));
	CompositeProcessor->SetProcessors(Processors);

	FMassProcessingContext ProcessingContext(*EntityManager);
	FGraphEventRef FinishEvent = UE::Mass::Executor::TriggerParallelTasks(*CompositeProcessor, MoveTemp(ProcessingContext), []() {});
	FinishEvent->Wait();

#if WITH_MASSENTITY_DEBUG
	// the pool was verified empty before the dispatch and nothing in this test destroys pooled buffers, so the
	// pool going from empty to populated proves a dispatched task handed its command buffer back. This relies on
	// the task-graph dispatch running processors with command buffer management enabled - the only mode in use;
	// should that ever change, this assertion is expected to fail and the test to be revisited
	INFO("The processor task's command buffer has been returned to the pool");
	CHECK(EntityManager->GetCommandBufferPool().DebugGetPooledBufferCount() >= 1);
#endif // WITH_MASSENTITY_DEBUG

	for (const FMassEntityHandle& Entity : Entities)
	{
		FMassEntityView View(*EntityManager, Entity);
		INFO("Deferred fragment should have been added once processing is done");
		CHECK(View.GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
	}
}

//----------------------------------------------------------------------//
// Multithreading.DeferredCommandsConcurrent - a variation on
// DeferredCommands: three dependency-free processors whose tasks the
// scheduler is free to execute concurrently, each deferring a tag add
// (rather than a fragment add) on every entity. The test verifies the
// deferred commands survive whatever schedule actually gets picked; the
// pool's contention behavior itself is pinned by the PoolContentionFallback
// test in MassCoverageCommandBufferTest.cpp (a WITH_MASSENTITY_DEBUG-only test).
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Multithreading::DeferredCommandsConcurrent", "[Mass][Multithreading]")
{
	const int32 NumToCreate = 200;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumToCreate, Entities);
	INFO("All requested entities have been created");
	CHECK(Entities.Num() == NumToCreate);

	TArray<UMassProcessor*> Processors;
	{
		UMassLLTProcessorBase* Proc = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
		Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
		{
			for (int32 EntityIndex = 0; EntityIndex < Context.GetNumEntities(); ++EntityIndex)
			{
				Context.Defer().AddTag<FTestTag_A>(Context.GetEntity(EntityIndex));
			}
		};
		Processors.Add(Proc);
	}
	{
		UMassLLTProcessorBase* Proc = NewTestProcessor<UMassLLTProcessor_B>(EntityManager);
		Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
		{
			for (int32 EntityIndex = 0; EntityIndex < Context.GetNumEntities(); ++EntityIndex)
			{
				Context.Defer().AddTag<FTestTag_B>(Context.GetEntity(EntityIndex));
			}
		};
		Processors.Add(Proc);
	}
	{
		UMassLLTProcessorBase* Proc = NewTestProcessor<UMassLLTProcessor_C>(EntityManager);
		Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
		{
			for (int32 EntityIndex = 0; EntityIndex < Context.GetNumEntities(); ++EntityIndex)
			{
				Context.Defer().AddTag<FTestTag_C>(Context.GetEntity(EntityIndex));
			}
		};
		Processors.Add(Proc);
	}

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	CompositeProcessor->SetGroupName(TEXT("Test"));
	CompositeProcessor->SetProcessors(Processors);

	FMassProcessingContext ProcessingContext(*EntityManager);
	FGraphEventRef FinishEvent = UE::Mass::Executor::TriggerParallelTasks(*CompositeProcessor, MoveTemp(ProcessingContext), []() {});
	FinishEvent->Wait();

	for (const FMassEntityHandle& Entity : Entities)
	{
		FMassEntityView View(*EntityManager, Entity);
		INFO("Entity carries the tag deferred by processor A");
		CHECK(View.HasTag<FTestTag_A>());
		INFO("Entity carries the tag deferred by processor B");
		CHECK(View.HasTag<FTestTag_B>());
		INFO("Entity carries the tag deferred by processor C");
		CHECK(View.HasTag<FTestTag_C>());
	}
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
