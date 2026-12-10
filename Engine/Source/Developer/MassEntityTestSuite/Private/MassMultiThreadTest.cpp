// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityManager.h"
#include "Mass/ProcessingContext.h"
#include "MassEntityTestTypes.h"
#include "MassEntitySettings.h"
#include "Mass/Executor.h"
#include "Mass/EntityView.h"
#include "Mass/ExecutionContext.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

//----------------------------------------------------------------------//
// tests 
//----------------------------------------------------------------------//
namespace FMassMultiThreadingTest
{

template<typename T>
static FName GetProcessorName()
{
	return T::StaticClass()->GetFName();
}

struct FMTTestBase : FEntityTestBase
{
	using Super = FExecutionTestBase;
	UMassCompositeProcessor* CompositeProcessor = nullptr;
	TArray<UMassTestProcessorBase*> Processors;
	TArray<FMassProcessorOrderInfo> Result;
	FGraphEventRef FinishEvent;
	TArray<FMassEntityHandle> Entities;

	virtual bool Update() override
	{
		// cannot do this in SetUp without adding a new virtual function for subtests to override
		if (CompositeProcessor == nullptr)
		{
			CompositeProcessor = NewObject<UMassCompositeProcessor>();
			CompositeProcessor->SetGroupName(TEXT("Test"));
			CompositeProcessor->SetProcessors(MakeArrayView<UMassProcessor*>((UMassProcessor**)Processors.GetData(), Processors.Num()));

			FMassProcessingContext Context(*EntityManager);
			FinishEvent = UE::Mass::Executor::TriggerParallelTasks(*CompositeProcessor, MoveTemp(Context), []() {});
		}

		if (FinishEvent->IsComplete())
		{
			// signal that we're done with this test
			return true;
		}
		return false;
	}
};

struct FMTTrivial : FMTTestBase
{
	using Super = FMTTestBase;
	const int32 NumToCreate = 200;
	int32 NumProcessed = 0;

	virtual bool SetUp() override
	{	
		if (!Super::SetUp())
		{
			return false;
		}

		EntityManager->BatchCreateEntities(IntsArchetype, NumToCreate, Entities);

		Processors.Reset();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));

			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
			Proc->ForEachEntityChunkExecutionFunction = [this](FMassExecutionContext& Context)
			{
				NumProcessed += Context.GetNumEntities();
			};
		}

		return true;
	}
	
	virtual void VerifyLatentResults() override
	{
		AITEST_EQUAL_LATENT("Expected to process all the created entities.", NumToCreate, NumProcessed);
	}
};
IMPLEMENT_AI_LATENT_TEST(FMTTrivial, "System.Mass.Multithreading.Trivial");


struct FMTBasic : FMTTestBase
{
	using Super = FMTTestBase;
	const int32 NumToCreate = 200;
	int32 NumProcessed = 0;

	virtual bool SetUp() override
	{
		if (!Super::SetUp())
		{
			return false;
		}

		EntityManager->BatchCreateEntities(FloatsIntsArchetype, NumToCreate, Entities);

		Processors.Reset();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_B>());
			Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			Proc->ForEachEntityChunkExecutionFunction = [this](FMassExecutionContext& Context)
			{
				const TArrayView<FTestFragment_Int> IntsList = Context.GetMutableFragmentView<FTestFragment_Int>();
				const TConstArrayView<FTestFragment_Float> FloatsList = Context.GetFragmentView<FTestFragment_Float>();
				for (int32 i = 0; i < Context.GetNumEntities(); ++i)
				{
					IntsList[i].Value = int(FloatsList[i].Value) + IntsList[i].Value;
				}
			};
		} 
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->GetMutableExecutionOrder().ExecuteAfter.Add(GetProcessorName<UMassTestProcessor_A>());
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
			Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
			Proc->ForEachEntityChunkExecutionFunction = [this](FMassExecutionContext& Context)
			{
				const TConstArrayView<FTestFragment_Int> IntsList = Context.GetFragmentView<FTestFragment_Int>();
				const TArrayView<FTestFragment_Float> FloatsList = Context.GetMutableFragmentView<FTestFragment_Float>();
				for (int32 i = 0; i < Context.GetNumEntities(); ++i)
				{
					FloatsList[i].Value = float(IntsList[i].Value * IntsList[i].Value);
				}
			};
		} 
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
			Proc->ForEachEntityChunkExecutionFunction = [this](FMassExecutionContext& Context)
			{
				int Index = 0;
				const TArrayView<FTestFragment_Int> IntsList = Context.GetMutableFragmentView<FTestFragment_Int>();
				for (int32 i = 0; i < Context.GetNumEntities(); ++i)
				{
					IntsList[i].Value = Index++;
				}
			};
		}

		return true;
	}

	virtual void VerifyLatentResults() override
	{
		for (int i = 0; i < Entities.Num(); ++i)
		{
			FMassEntityView View(FloatsIntsArchetype, Entities[i]);
			AITEST_EQUAL_LATENT(TEXT("Should have predicted values"), View.GetFragmentData<FTestFragment_Int>().Value, i*i + i);
		}
	}
};
IMPLEMENT_AI_LATENT_TEST(FMTBasic, "System.Mass.Multithreading.Basic");

// Verifies that commands deferred by processors running through the task-graph dispatch path
// (FMassProcessorTask::DoTask) survive and get flushed by the parallel executor's completion task, and - in
// WITH_MASSENTITY_DEBUG builds, starting from an asserted-empty pool - that the task's command buffer was
// handed back to the entity manager's pool.
struct FMTDeferredCommands : FMTTestBase
{
	using Super = FMTTestBase;
	const int32 NumToCreate = 200;

	virtual bool SetUp() override
	{
		if (!Super::SetUp())
		{
			return false;
		}

#if WITH_MASSENTITY_DEBUG
		// the pool-population conclusion in VerifyLatentResults needs an empty starting pool to be meaningful,
		// so verify the baseline rather than assuming it
		AITEST_EQUAL("Pool starts out empty in this fixture", EntityManager->GetCommandBufferPool().DebugGetPooledBufferCount(), 0);
#endif // WITH_MASSENTITY_DEBUG

		EntityManager->BatchCreateEntities(FloatsArchetype, NumToCreate, Entities);

		Processors.Reset();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));

			Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
			{
				for (int32 i = 0; i < Context.GetNumEntities(); ++i)
				{
					Context.Defer().AddFragment<FTestFragment_Int>(Context.GetEntity(i));
				}
			};
		}

		return true;
	}

	virtual void VerifyLatentResults() override
	{
		AITEST_EQUAL_LATENT(TEXT("All requested entities have been created"), Entities.Num(), NumToCreate);

#if WITH_MASSENTITY_DEBUG
		// the pool was verified empty in SetUp and nothing in this test destroys pooled buffers, so the pool
		// going from empty to populated proves a dispatched task handed its command buffer back. This relies on
		// the task-graph dispatch running processors with command buffer management enabled - the only mode in
		// use; should that ever change, this assertion is expected to fail and the test to be revisited
		AITEST_TRUE_LATENT(TEXT("The processor task's command buffer has been returned to the pool")
			, EntityManager->GetCommandBufferPool().DebugGetPooledBufferCount() >= 1);
#endif // WITH_MASSENTITY_DEBUG

		for (const FMassEntityHandle& Entity : Entities)
		{
			FMassEntityView View(*EntityManager, Entity);
			AITEST_NOT_NULL_LATENT(TEXT("Deferred fragment should have been added once processing is done")
				, View.GetFragmentDataPtr<FTestFragment_Int>());
		}
	}
};
IMPLEMENT_AI_LATENT_TEST(FMTDeferredCommands, "System.Mass.Multithreading.DeferredCommands");

// A variation on FMTDeferredCommands: three dependency-free processors whose tasks the scheduler is free to
// execute concurrently, each deferring a tag add (rather than a fragment add) on every entity. The test verifies
// the deferred commands survive whatever schedule actually gets picked; the pool's contention behavior itself is
// pinned by FCommandBufferPool_ContentionFallback in MassCommandBufferTest.cpp (a WITH_MASSENTITY_DEBUG-only test).
struct FMTDeferredCommandsConcurrent : FMTTestBase
{
	using Super = FMTTestBase;
	const int32 NumToCreate = 200;

	virtual bool SetUp() override
	{
		if (!Super::SetUp())
		{
			return false;
		}

		EntityManager->BatchCreateEntities(FloatsArchetype, NumToCreate, Entities);

		Processors.Reset();
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_A>(EntityManager));
			Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
			{
				for (int32 i = 0; i < Context.GetNumEntities(); ++i)
				{
					Context.Defer().AddTag<FTestTag_A>(Context.GetEntity(i));
				}
			};
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_B>(EntityManager));
			Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
			{
				for (int32 i = 0; i < Context.GetNumEntities(); ++i)
				{
					Context.Defer().AddTag<FTestTag_B>(Context.GetEntity(i));
				}
			};
		}
		{
			UMassTestProcessorBase* Proc = Processors.Add_GetRef(NewTestProcessor<UMassTestProcessor_C>(EntityManager));
			Proc->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
			Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context)
			{
				for (int32 i = 0; i < Context.GetNumEntities(); ++i)
				{
					Context.Defer().AddTag<FTestTag_C>(Context.GetEntity(i));
				}
			};
		}

		return true;
	}

	virtual void VerifyLatentResults() override
	{
		AITEST_EQUAL_LATENT(TEXT("All requested entities have been created"), Entities.Num(), NumToCreate);

		for (const FMassEntityHandle& Entity : Entities)
		{
			FMassEntityView View(*EntityManager, Entity);
			AITEST_TRUE_LATENT(TEXT("Entity carries the tag deferred by processor A"), View.HasTag<FTestTag_A>());
			AITEST_TRUE_LATENT(TEXT("Entity carries the tag deferred by processor B"), View.HasTag<FTestTag_B>());
			AITEST_TRUE_LATENT(TEXT("Entity carries the tag deferred by processor C"), View.HasTag<FTestTag_C>());
		}
	}
};
IMPLEMENT_AI_LATENT_TEST(FMTDeferredCommandsConcurrent, "System.Mass.Multithreading.DeferredCommandsConcurrent");

} // FMassMultiThreadingTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
