// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "HAL/IConsoleManager.h"
#include "MassArchetypeData.h"
#include "MassProcessingThreadMark.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/ExecutionContext.h"
#include "Mass/Executor.h"
#include "Mass/FragmentAccessDetection.h"
#include "Mass/ProcessingContext.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

#include <atomic>

UE_DISABLE_OPTIMIZATION_SHIP

#if WITH_MASSENTITY_DEBUG

namespace UE::Mass::LLT::ExternalFragmentAccess
{
//-----------------------------------------------------------------------------
// Verifies mass.debug.DetectExternalFragmentAccess: acquiring fragment memory during a processing window from a
// thread not marked as executing Mass framework code is a violation, while the same acquisition outside a window,
// from framework-driven execution (synchronous or parallel), under an explicit sanction scope, or from command
// execution during the flush stays silent. Silence is asserted through the detector's report counter, so the
// assertions stay valid regardless of ensure-latching behavior elsewhere in the process.
//
// The violating cases fire a `testableEnsureMsgf` (ArchetypeData.cpp / ProcessingThreadMark.cpp). Those are absorbed
// with a parameterless FEnsureScope; its GetCount() is deliberately not asserted, since ensureMsgf is one-shot per
// callsite per process and Catch2 randomizes test order. The report counter increments before the ensure, so the
// delta assertions below stay exact regardless of which test reaches a callsite first.
//-----------------------------------------------------------------------------

/** Sets the detector CVar for the duration of a test, restoring the previous value on destruction. */
struct FScopedDetectorMode
{
	explicit FScopedDetectorMode(const int32 Mode)
		: CVar(IConsoleManager::Get().FindConsoleVariable(TEXT("mass.debug.DetectExternalFragmentAccess")))
	{
		INFO("mass.debug.DetectExternalFragmentAccess console variable is expected to exist");
		REQUIRE(CVar != nullptr);
		SavedValue = CVar->GetInt();
		// Current priority, so a value previously set from the console cannot silently outrank the test's.
		CVar->SetWithCurrentPriority(Mode);
	}
	~FScopedDetectorMode()
	{
		if (CVar)
		{
			CVar->SetWithCurrentPriority(SavedValue);
		}
	}

	FScopedDetectorMode(const FScopedDetectorMode&) = delete;
	FScopedDetectorMode(FScopedDetectorMode&&) = delete;
	FScopedDetectorMode& operator=(const FScopedDetectorMode&) = delete;
	FScopedDetectorMode& operator=(FScopedDetectorMode&&) = delete;

private:
	IConsoleVariable* CVar = nullptr;
	int32 SavedValue = 0;
};

//-----------------------------------------------------------------------------
// Fragment acquisition on the game thread while a processing window is open, with no framework mark on the thread,
// fires exactly one report; the identical acquisition with no window open fires nothing.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::UnmarkedAccessDetected", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	const FScopedDetectorMode DetectorMode(2);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
	INFO("Test entity creation is expected to succeed");
	CHECK(Entity.IsValid());

	// No processing window open: acquisition is silent.
	const int32 ReportsBeforeIdleAccess = UE::Mass::Debug::GetExternalAccessReportCount();
	EntityManager->GetFragmentDataChecked<FTestFragment_Int>(Entity);
	INFO("Acquisition with no window open is expected to stay silent");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBeforeIdleAccess);

	{
		// Emulate "a processor is currently ticking" without marking this thread as framework code -
		// the shape of gameplay code poking fragments mid-window through a stashed manager reference.
		FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();

		FEnsureScope EnsureScope;
		const int32 ReportsBefore = UE::Mass::Debug::GetExternalAccessReportCount();
		EntityManager->GetFragmentDataChecked<FTestFragment_Int>(Entity);
		INFO("Acquisition during an open window on an unmarked thread is expected to report exactly once");
		CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore + 1);
	}
}

//-----------------------------------------------------------------------------
// FMassEntityView fragment access from inside a processor executed through the standard pipeline is framework-marked
// and stays silent, even though the view hands out mutable pointers.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::ProcessorAccessSilent", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	const FScopedDetectorMode DetectorMode(2);
	const int32 ReportsBefore = UE::Mass::Debug::GetExternalAccessReportCount();

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, 16, Entities);
	INFO("Batch creation is expected to produce the requested entity count");
	REQUIRE(Entities.Num() == 16);
	const FMassEntityHandle TargetEntity = Entities[0];

	int32 AccessCount = 0;
	UMassLLTProcessorBase* Processor = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	Processor->ForEachEntityChunkExecutionFunction = [this, TargetEntity, &AccessCount](FMassExecutionContext& Context)
	{
		// Arbitrary-entity access from processor code - the pattern the thread mark must sanction.
		const FMassEntityView View(*EntityManager.Get(), TargetEntity);
		if (View.GetFragmentDataPtr<FTestFragment_Int>() != nullptr)
		{
			++AccessCount;
		}
	};

	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	UE::Mass::Executor::Run(*Processor, ProcessingContext);

	INFO("The processor's execution function is expected to have accessed the fragment");
	CHECK(AccessCount > 0);
	INFO("Framework-driven access is expected to stay silent");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore);
}

//-----------------------------------------------------------------------------
// The same contract holds when the processor's query executes its chunks in parallel: worker threads inherit the
// sanction from the processor-typed execution context, wherever the task graph places the work.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::ParallelProcessorAccessSilent", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	if (FPlatformProcess::SupportsMultithreading() == false)
	{
		// Without worker threads the parallel path degenerates to the synchronous one, proving nothing extra.
		return;
	}

	const FScopedDetectorMode DetectorMode(2);
	const int32 ReportsBefore = UE::Mass::Debug::GetExternalAccessReportCount();

	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype).GetNumEntitiesPerChunk();
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, 8 * EntitiesPerChunk, Entities);
	INFO("Batch creation is expected to produce the requested entity count");
	REQUIRE(Entities.Num() == 8 * EntitiesPerChunk);
	const FMassEntityHandle TargetEntity = Entities[0];

	std::atomic<int32> AccessCount = 0;
	UMassLLTProcessorBase* Processor = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	Processor->SetUseParallelForEachEntityChunk(true);
	Processor->ForEachEntityChunkExecutionFunction = [this, TargetEntity, &AccessCount](FMassExecutionContext& Context)
	{
		const FMassEntityView View(*EntityManager.Get(), TargetEntity);
		if (View.GetFragmentDataPtr<FTestFragment_Int>() != nullptr)
		{
			++AccessCount;
		}
	};

	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	UE::Mass::Executor::Run(*Processor, ProcessingContext);

	INFO("The chunk execution function is expected to have run");
	CHECK(AccessCount.load() > 0);
	INFO("Framework-driven parallel chunk access is expected to stay silent");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore);
}

//-----------------------------------------------------------------------------
// An ad hoc query run with a Local execution context while a processing window is open IS a violation: the archetype
// execution path deliberately leaves such contexts unmarked. One entity, one chunk, one requirement - exactly one
// fragment view gets bound, so exactly one report.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::LocalContextQueryDetected", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	const FScopedDetectorMode DetectorMode(2);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
	INFO("Test entity creation is expected to succeed");
	CHECK(Entity.IsValid());

	FMassEntityQuery Query(EntityManager);
	Query.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);

	FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();

	FEnsureScope EnsureScope;
	const int32 ReportsBefore = UE::Mass::Debug::GetExternalAccessReportCount();

	int32 EntitiesSeen = 0;
	FMassExecutionContext Context = EntityManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
	// The query context would otherwise flush deferred commands on scope exit, which is refused (and ensures)
	// while the emulated processing window is still open.
	Context.SetFlushDeferredCommands(false);
	Query.ForEachEntityChunk(Context, [&EntitiesSeen](FMassExecutionContext& ChunkContext)
	{
		EntitiesSeen += ChunkContext.GetNumEntities();
	});

	INFO("The ad hoc query is expected to have visited the entity");
	CHECK(EntitiesSeen == 1);
	INFO("Binding fragment views from a Local context during an open window is expected to report exactly once");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore + 1);
}

//-----------------------------------------------------------------------------
// FScopedSanctionedFragmentAccess silences the detector - the sanction mechanism external introspection tooling is
// expected to hold. A control access without the sanction runs first, so the test can tell "the sanction works"
// apart from "the detector never fired at all".
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::SanctionedAccessSilent", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	const FScopedDetectorMode DetectorMode(2);
	const int32 ReportsBefore = UE::Mass::Debug::GetExternalAccessReportCount();

	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

	FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();

	FEnsureScope EnsureScope;
	// Control: the identical access without the sanction must report, proving the detector is live.
	EntityManager->GetFragmentDataChecked<FTestFragment_Int>(Entity);
	INFO("The unsanctioned control access is expected to report");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore + 1);

	{
		const UE::Mass::Debug::FScopedSanctionedFragmentAccess SanctionedAccess;
		EntityManager->GetFragmentDataChecked<FTestFragment_Int>(Entity);
	}

	INFO("Sanctioned access during an open window is expected to stay silent");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore + 1);
}

//-----------------------------------------------------------------------------
// Synchronous fragment access from a command lambda executing during FlushCommands is sanctioned framework
// execution and stays silent; the write goes through.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::CommandFlushAccessSilent", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	const FScopedDetectorMode DetectorMode(2);
	const int32 ReportsBefore = UE::Mass::Debug::GetExternalAccessReportCount();

	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

	EntityManager->Defer().PushCommand<FMassDeferredSetCommand>([Entity](FMassEntityManager& CallbackEntityManager)
		{
			FTestFragment_Int& Fragment = CallbackEntityManager.GetFragmentDataChecked<FTestFragment_Int>(Entity);
			Fragment.Value = FTestFragment_Int::TestIntValue;
		});
	EntityManager->FlushCommands();

	INFO("The command lambda's synchronous write is expected to have gone through");
	CHECK(EntityManager->GetFragmentDataChecked<FTestFragment_Int>(Entity).Value == FTestFragment_Int::TestIntValue);
	INFO("Command execution during the flush is expected to stay silent");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore);
}

//-----------------------------------------------------------------------------
// The archetype-level conditional mark on its own, with no executor-placed mark anywhere on the thread: a
// Processor-typed context driven directly through a registered query during an open window binds fragment views
// silently, while the Local-context equivalent (LocalContextQueryDetected above) reports. Runs single-threaded,
// unlike the parallel-pipeline test, so the conditional branch stays covered in -nothreading runs too.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::ProcessorContextTypeSanctionsBinding", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	const FScopedDetectorMode DetectorMode(2);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

	UMassLLTProcessorBase* Processor = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	Processor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);

	FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
	const int32 ReportsBefore = UE::Mass::Debug::GetExternalAccessReportCount();

	int32 EntitiesSeen = 0;
	FMassExecutionContext Context = EntityManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
	Context.SetExecutionType(EMassExecutionContextType::Processor);
	Context.SetFlushDeferredCommands(false);
	Processor->EntityQuery.ForEachEntityChunk(Context, [&EntitiesSeen](FMassExecutionContext& ChunkContext)
	{
		EntitiesSeen += ChunkContext.GetNumEntities();
	});

	INFO("The query is expected to have visited the entity");
	CHECK(EntitiesSeen == 1);
	INFO("Binding fragment views from a Processor-typed context is expected to stay silent");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore);
}

//-----------------------------------------------------------------------------
// The thread marks form a per-thread stack that discriminates by manager and composes under nesting, and the
// sanction scope counts rather than toggles. This is the bookkeeping every other test relies on implicitly.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::ThreadMarkNestingComposes", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	// A second manager purely as a distinct identity for the marks; scopes never dereference it. Deliberately
	// left uninitialized and unused otherwise - spawning anything on it would reach archetype initialization's
	// AsWeak(), which check()s on managers that no shared pointer owns.
	const FMassEntityManager SecondManager;

	INFO("The thread starts unmarked");
	CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager));
	{
		const UE::Mass::FProcessingThreadScope OuterScope(*EntityManager);
		INFO("Marked for the first manager");
		CHECK(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager));
		INFO("Not marked for the second manager");
		CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(SecondManager));
		{
			const UE::Mass::FProcessingThreadScope SecondManagerScope(SecondManager);
			INFO("Marked for both managers while nested");
			CHECK((UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager)
				&& UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(SecondManager)));
			{
				const UE::Mass::FProcessingThreadScope InnerRepeatScope(*EntityManager);
				INFO("Marked with a repeated manager on the stack");
				CHECK(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager));
			}
			INFO("Still marked for the first manager after the repeated scope closed");
			CHECK(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager));
			INFO("Still marked for the second manager");
			CHECK(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(SecondManager));
		}
		INFO("Unmarked for the second manager after its scope closed");
		CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(SecondManager));
		INFO("Still marked for the first manager");
		CHECK(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager));

		// An inert scope must neither mark nor disturb the stack.
		{
			const UE::Mass::FProcessingThreadScope InertScope(SecondManager, /*bInActive=*/false);
			INFO("An inert scope does not mark");
			CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(SecondManager));
		}
		INFO("The stack survives an inert scope");
		CHECK(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager));
	}
	INFO("The thread ends unmarked");
	CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager));

	INFO("The thread starts unsanctioned");
	CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadSanctionedForFragmentAccess());
	{
		const UE::Mass::Debug::FScopedSanctionedFragmentAccess OuterSanction;
		{
			const UE::Mass::Debug::FScopedSanctionedFragmentAccess InnerSanction;
			INFO("Sanctioned while nested");
			CHECK(UE::Mass::Debug::IsCurrentThreadSanctionedForFragmentAccess());
		}
		INFO("Still sanctioned after the inner scope closed - the sanction counts, it does not toggle");
		CHECK(UE::Mass::Debug::IsCurrentThreadSanctionedForFragmentAccess());
	}
	INFO("The thread ends unsanctioned");
	CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadSanctionedForFragmentAccess());
}

//-----------------------------------------------------------------------------
// Destroying a mark out of creation order is reported AND repaired: the dying scope gets unlinked from the thread's
// chain instead of overwriting the chain's head, so scopes still alive above it stay marked and walkable.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::ThreadMarkOutOfOrderDestructionRepaired"
	, "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	// A second manager purely as a distinct identity for the marks (see ThreadMarkNestingComposes).
	const FMassEntityManager SecondManager;

	// Heap-held so the destruction order can deliberately invert the creation order: plain locals would
	// destroy inner-first, which is the order the chain expects. Resetting the outer scope while the inner
	// one is still alive is the out-of-order case under test.
	TUniquePtr<UE::Mass::FProcessingThreadScope> OuterScope = MakeUnique<UE::Mass::FProcessingThreadScope>(*EntityManager);
	TUniquePtr<UE::Mass::FProcessingThreadScope> InnerScope = MakeUnique<UE::Mass::FProcessingThreadScope>(SecondManager);
	{
		FEnsureScope EnsureScope;
		OuterScope.Reset();
	}

	INFO("The out-of-order-destroyed scope's manager is expected to be unmarked");
	CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(*EntityManager));
	INFO("The scope still alive above the destroyed one is expected to keep its manager marked");
	CHECK(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(SecondManager));

	InnerScope.Reset();
	INFO("The thread ends unmarked");
	CHECK_FALSE(UE::Mass::Debug::IsCurrentThreadInsideMassProcessing(SecondManager));
}

//-----------------------------------------------------------------------------
// The property the co-owned window-state block exists to provide: an archetype kept alive by a retained
// FMassArchetypeHandle past its manager's destruction stays safely accessible with the detector on. The guard
// reads the surviving block, finds no window open, and returns without ever touching the destroyed manager -
// while a live window on an unrelated manager keeps the global early-out from short-circuiting the interesting path.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ExternalFragmentAccess::ArchetypeOutlivesManager", "[Mass][ExternalFragmentAccess][Debug]")
{
	REQUIRE(EntityManager);
	const FScopedDetectorMode DetectorMode(2);
	const int32 ReportsBefore = UE::Mass::Debug::GetExternalAccessReportCount();

	FMassArchetypeHandle RetainedArchetype;
	FMassEntityView RetainedView;
	{
		// Deliberately no PostInitialize: this manager needs archetypes and plain entity creation only, and
		// skipping it keeps this manager out of the debugger UI's processor-provider bookkeeping and
		// spawns no relation observer processors (which would need a package-owner to be outered to).
		const TSharedRef<FMassEntityManager> LocalManager = MakeShareable(new FMassEntityManager(GetTransientPackageAsObject()));
		LocalManager->SetDebugName(TEXT("ArchetypeOutlivesManagerTest"));
		FMassEntityManagerStorageInitParams InitializationParams;
		InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
		LocalManager->Initialize(InitializationParams);

		const UScriptStruct* FragmentType = FTestFragment_Int::StaticStruct();
		RetainedArchetype = LocalManager->CreateArchetype(MakeArrayView(&FragmentType, 1));
		const FMassEntityHandle Entity = LocalManager->CreateEntity(RetainedArchetype);
		RetainedView = FMassEntityView(RetainedArchetype, Entity);
		FTestFragment_Int* InitialFragment = RetainedView.GetFragmentDataPtr<FTestFragment_Int>();
		INFO("The freshly created entity is expected to serve fragment access");
		REQUIRE(InitialFragment != nullptr);
		InitialFragment->Value = FTestFragment_Int::TestIntValue;
	}
	// The local manager is destroyed; RetainedArchetype keeps its archetype (and chunk memory) alive.

	FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();

	FTestFragment_Int* Fragment = RetainedView.GetFragmentDataPtr<FTestFragment_Int>();
	INFO("The surviving archetype is expected to still serve fragment access");
	REQUIRE(Fragment != nullptr);
	INFO("The fragment is expected to hold the value written before the manager's destruction");
	CHECK(Fragment->Value == FTestFragment_Int::TestIntValue);
	INFO("Access to an archetype whose manager is gone is expected to stay silent");
	CHECK(UE::Mass::Debug::GetExternalAccessReportCount() == ReportsBefore);
}

} // namespace UE::Mass::LLT::ExternalFragmentAccess

#endif // WITH_MASSENTITY_DEBUG

UE_ENABLE_OPTIMIZATION_SHIP
