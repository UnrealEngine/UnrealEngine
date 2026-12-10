// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ModuleElementLedger.h"
#include "Mass/TestableEnsures.h"
#include "MassArchetypeData.h"
#include "MassEntityTestTypes.h"
#include "MassUnloadingTestUtils.h"
#include "Misc/ScopeExit.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassEntityManagerUnloadTest
{

namespace UnloadingModule = UE::Mass::Test::UnloadingModule;

/**
 * Shared setup for tests of the entity manager's InstanceData-stage unload participant: loads the fodder module,
 * resolves the types the tests compose entities from,
 * and restores the fodder package's ledger record on exit so the tests stay independent.
 * The fodder module is not a link dependency, so its types are reached by name.
 */
struct FEntityManagerUnloadTestBase : FEntityTestBase
{
	UPackage* FodderPackage = nullptr;
	const UScriptStruct* FodderFragment = nullptr;
	const UScriptStruct* FodderTag = nullptr;
	const UScriptStruct* FodderChunkFragment = nullptr;
	const UScriptStruct* FodderSharedFragment = nullptr;
	const UScriptStruct* FodderSparseFragment = nullptr;

	bool ResolveFodderTypes()
	{
		AITEST_NOT_NULL("The sacrificial module is expected to load", UnloadingModule::LoadTestTypesModule());

		FodderPackage = FindPackage(nullptr, UnloadingModule::ScriptPackagePath);
		AITEST_NOT_NULL("The sacrificial module's script package is expected to resolve", FodderPackage);
		FodderFragment = FindObject<UScriptStruct>(FodderPackage, TEXT("MassUnloadingTestFragment_Int"));
		AITEST_NOT_NULL("The sacrificial fragment type is expected to exist", FodderFragment);
		FodderTag = FindObject<UScriptStruct>(FodderPackage, TEXT("MassUnloadingTestTag"));
		AITEST_NOT_NULL("The sacrificial tag type is expected to exist", FodderTag);
		FodderChunkFragment = FindObject<UScriptStruct>(FodderPackage, TEXT("MassUnloadingTestChunkFragment"));
		AITEST_NOT_NULL("The sacrificial chunk fragment type is expected to exist", FodderChunkFragment);
		FodderSharedFragment = FindObject<UScriptStruct>(FodderPackage, TEXT("MassUnloadingTestSharedFragment"));
		AITEST_NOT_NULL("The sacrificial shared fragment type is expected to exist", FodderSharedFragment);
		FodderSparseFragment = FindObject<UScriptStruct>(FodderPackage, TEXT("MassUnloadingTestSparseFragment"));
		AITEST_NOT_NULL("The sacrificial sparse fragment type is expected to exist", FodderSparseFragment);

		AITEST_TRUE("The sacrificial package is expected to be Mass-relevant"
			, UnloadingModule::RestoreFodderPackageLedgerRecord(FodderPackage->GetFName()));
		return true;
	}

	virtual void TearDown() override
	{
		// the record restore also covers failure paths, so later fodder tests start from a seen package
		UnloadingModule::BroadcastRegisteredFor(UnloadingModule::ModuleName);
		FEntityTestBase::TearDown();
	}
};

/**
 * The migrate path: an entity whose composition mixes dying fragment, tag and chunk-fragment types with surviving ones
 * ends up in an archetype stripped of the dying types, with the surviving fragment's value intact.
 * The swept composition also leaves the archetype lookup: recreating it post-sweep yields a fresh archetype rather than
 * resurrecting the swept one.
 */
struct FEntityManagerUnload_MigratesMixedComposition : FEntityManagerUnloadTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		if (!ResolveFodderTypes())
		{
			return false;
		}

		FMassArchetypeCompositionDescriptor Composition;
		Composition.Add(TNotNull<const UScriptStruct*>(FodderFragment));
		Composition.Add(TNotNull<const UScriptStruct*>(FodderTag));
		Composition.Add(TNotNull<const UScriptStruct*>(FodderChunkFragment));
		Composition.Add(TNotNull<const UScriptStruct*>(FTestFragment_Int::StaticStruct()));
		// a surviving chunk fragment, so a post-sweep chunk query has something to bind on the migrated target
		Composition.Add(TNotNull<const UScriptStruct*>(FTestChunkFragment_Int::StaticStruct()));
		const FMassArchetypeHandle MixedArchetype = EntityManager->CreateArchetype(Composition);
		AITEST_TRUE("The mixed archetype is expected to be created", MixedArchetype.IsValid());

		const FMassEntityHandle Entity = EntityManager->CreateEntity(MixedArchetype);
		EntityManager->GetFragmentDataChecked<FTestFragment_Int>(Entity).Value = 42;

		AITEST_TRUE("The unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FodderPackage->GetFName()));

		AITEST_TRUE("The entity is expected to survive the migration", EntityManager->IsEntityActive(Entity));
		const FMassArchetypeHandle MigratedArchetype = EntityManager->GetArchetypeForEntity(Entity);
		AITEST_NOT_EQUAL("The entity is expected to have left the dying archetype", MigratedArchetype, MixedArchetype);
		const FMassElementBitSet& MigratedComposition = MigratedArchetype.GetCompositionBitSetChecked();
		AITEST_FALSE("The migrated composition is expected to have dropped the dying fragment"
			, MigratedComposition.Contains(TNotNull<const UScriptStruct*>(FodderFragment)));
		AITEST_FALSE("The migrated composition is expected to have dropped the dying tag"
			, MigratedComposition.Contains(TNotNull<const UScriptStruct*>(FodderTag)));
		AITEST_FALSE("The migrated composition is expected to have dropped the dying chunk fragment"
			, MigratedComposition.Contains(TNotNull<const UScriptStruct*>(FodderChunkFragment)));
		AITEST_TRUE("The migrated composition is expected to keep the surviving fragment"
			, MigratedComposition.Contains(TNotNull<const UScriptStruct*>(FTestFragment_Int::StaticStruct())));
		AITEST_EQUAL("The surviving fragment's value is expected to be preserved"
			, EntityManager->GetFragmentDataChecked<FTestFragment_Int>(Entity).Value, 42);
		AITEST_TRUE("The migrated composition is expected to keep the surviving chunk fragment"
			, MigratedComposition.Contains(TNotNull<const UScriptStruct*>(FTestChunkFragment_Int::StaticStruct())));

		{
			FMassEntityQuery ChunkQuery(EntityManager);
			ChunkQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
			ChunkQuery.AddChunkRequirement<FTestChunkFragment_Int>(EMassFragmentAccess::ReadOnly);
			int32 EntitiesSeen = 0;
			FMassExecutionContext ExecContext(*EntityManager.Get());
			ChunkQuery.ForEachEntityChunk(ExecContext, [&EntitiesSeen](FMassExecutionContext& ChunkContext)
				{
					EntitiesSeen += ChunkContext.GetNumEntities();
				});
			AITEST_EQUAL("A query binding the surviving chunk fragment is expected to reach the migrated entity", EntitiesSeen, 1);
		}

		// the swept archetype keeps the dying bits in its composition while its chunk-fragment template lost the dying entry,
		// so a query caching against it would fail to map the dying chunk requirement
		{
			FMassEntityQuery DyingQuery(EntityManager);
			DyingQuery.AddRequirement(FodderFragment, EMassFragmentAccess::ReadOnly);
			DyingQuery.AddChunkRequirement(TNotNull<const UScriptStruct*>(FodderChunkFragment), EMassFragmentAccess::ReadOnly);
			DyingQuery.CacheArchetypes();
			AITEST_EQUAL("A query on the dying types is expected to match no archetype once the sweep retired them"
				, DyingQuery.GetArchetypes().Num(), 0);
		}

		// the simulated unload leaves the types alive, so recreating the swept composition is legal
		// a dropped lookup row means a fresh archetype rather than the swept one with the same hash
		const FMassArchetypeHandle RecreatedArchetype = EntityManager->CreateArchetype(Composition);
		AITEST_TRUE("Recreating the swept composition is expected to work", RecreatedArchetype.IsValid());
		AITEST_NOT_EQUAL("The swept archetype is expected to not be resurrected by the recreation", RecreatedArchetype, MixedArchetype);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityManagerUnload_MigratesMixedComposition, "System.Mass.EntityManager.Unload.MigratesMixedComposition");

/** The destroy path: an entity composed purely of dying element types is destroyed by the sweep (default CVar). */
struct FEntityManagerUnload_DestroysFullyDyingComposition : FEntityManagerUnloadTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		if (!ResolveFodderTypes())
		{
			return false;
		}

		FMassArchetypeCompositionDescriptor Composition;
		Composition.Add(TNotNull<const UScriptStruct*>(FodderFragment));
		Composition.Add(TNotNull<const UScriptStruct*>(FodderTag));
		const FMassArchetypeHandle DyingArchetype = EntityManager->CreateArchetype(Composition);
		const FMassEntityHandle Entity = EntityManager->CreateEntity(DyingArchetype);
		AITEST_TRUE("The fodder-only entity is expected to be created", EntityManager->IsEntityActive(Entity));

		AITEST_TRUE("The unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FodderPackage->GetFName()));

		AITEST_FALSE("An entity whose whole composition is dying is expected to be destroyed", EntityManager->IsEntityActive(Entity));
		// the destroy branch drops the lookup row too, not just the migrate branch
		AITEST_NOT_EQUAL("The destroyed entities' archetype is expected to not be resurrected by a recreation"
			, EntityManager->CreateArchetype(Composition), DyingArchetype);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityManagerUnload_DestroysFullyDyingComposition, "System.Mass.EntityManager.Unload.DestroysFullyDyingComposition");

/** With mass.ModuleUnload.DestroyEmptiedEntities off, a fully dying composition migrates to the empty archetype instead. */
struct FEntityManagerUnload_KeepsEmptiedEntitiesWhenConfigured : FEntityManagerUnloadTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		if (!ResolveFodderTypes())
		{
			return false;
		}

		IConsoleVariable* DestroyEmptiedCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("mass.ModuleUnload.DestroyEmptiedEntities"));
		AITEST_NOT_NULL("The DestroyEmptiedEntities console variable is expected to exist", DestroyEmptiedCVar);
		const bool bSavedDestroyEmptied = DestroyEmptiedCVar->GetBool();
		DestroyEmptiedCVar->Set(false);
		ON_SCOPE_EXIT
		{
			DestroyEmptiedCVar->Set(bSavedDestroyEmptied);
		};
		AITEST_FALSE("The DestroyEmptiedEntities console variable is expected to accept the override", DestroyEmptiedCVar->GetBool());

		FMassArchetypeCompositionDescriptor Composition;
		Composition.Add(TNotNull<const UScriptStruct*>(FodderFragment));
		const FMassEntityHandle Entity = EntityManager->CreateEntity(EntityManager->CreateArchetype(Composition));

		AITEST_TRUE("The unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FodderPackage->GetFName()));

		AITEST_TRUE("The emptied entity is expected to be kept alive", EntityManager->IsEntityActive(Entity));
		AITEST_EQUAL("The emptied entity is expected to land in the empty archetype"
			, EntityManager->GetArchetypeForEntity(Entity), EmptyArchetype);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityManagerUnload_KeepsEmptiedEntitiesWhenConfigured
	, "System.Mass.EntityManager.Unload.KeepsEmptiedEntitiesWhenConfigured");

/**
 * The shared-value scrub: a dying shared fragment's hosted value is neutralized in place - every holder of the
 * shared block sees the payload destroyed and the block retargeted to the sentinel type - while the entity itself
 * migrates off the shared bit.
 */
struct FEntityManagerUnload_NeutralizesSharedFragmentValues : FEntityManagerUnloadTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		if (!ResolveFodderTypes())
		{
			return false;
		}

		FInstancedStruct SharedValue;
		SharedValue.InitializeAs(FodderSharedFragment);
		const FSharedStruct SharedFragment = EntityManager->GetOrCreateSharedFragment(*FodderSharedFragment, SharedValue.GetMemory());
		FSharedStruct HeldCopy = SharedFragment;

		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
		AITEST_TRUE("Adding the dying shared fragment to the entity is expected to work"
			, EntityManager->AddSharedFragmentToEntity(Entity, SharedFragment));

		AITEST_TRUE("The unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FodderPackage->GetFName()));

		AITEST_TRUE("The entity is expected to survive the migration", EntityManager->IsEntityActive(Entity));
		AITEST_FALSE("The migrated composition is expected to have dropped the dying shared fragment"
			, EntityManager->GetArchetypeForEntity(Entity).GetCompositionBitSetChecked()
				.Contains(TNotNull<const UScriptStruct*>(FodderSharedFragment)));
		AITEST_NOT_EQUAL("An outside holder's shared block is expected to be neutralized - retargeted off the dying type"
			, HeldCopy.GetScriptStruct(), FodderSharedFragment);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityManagerUnload_NeutralizesSharedFragmentValues, "System.Mass.EntityManager.Unload.NeutralizesSharedFragmentValues");

#if WITH_MASSENTITY_DEBUG
/**
 * The sparse scrub: a dying sparse fragment's instances leave the sparse storage while the carrying entity - whose
 * archetype composition never held the sparse bit - stays where it was.
 */
struct FEntityManagerUnload_PurgesSparseElements : FEntityManagerUnloadTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		if (!ResolveFodderTypes())
		{
			return false;
		}

		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
		EntityManager->BatchAddElementToEntities(MakeArrayView(&Entity, 1), TNotNull<const UScriptStruct*>(FodderSparseFragment));
		AITEST_EQUAL("The dying sparse element instance is expected to be stored"
			, static_cast<int32>(EntityManager->DebugGetSparseElementsStorage()
				.GetNumElementsOfType(TNotNull<const UScriptStruct*>(FodderSparseFragment))), 1);
		const FMassArchetypeData& IntsArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype);
		AITEST_TRUE("The carrying entity's chunk is expected to record the dying sparse element's presence"
			, IntsArchetypeData.HasSparseElementForEntity(TNotNull<const UScriptStruct*>(FodderSparseFragment), Entity));

		AITEST_TRUE("The unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FodderPackage->GetFName()));

		AITEST_TRUE("The carrying entity is expected to survive - it holds nothing dying besides the sparse element"
			, EntityManager->IsEntityActive(Entity));
		AITEST_EQUAL("The carrying entity's archetype is expected to be untouched"
			, EntityManager->GetArchetypeForEntity(Entity), IntsArchetype);
		AITEST_EQUAL("The dying sparse element's pool is expected to be dropped"
			, static_cast<int32>(EntityManager->DebugGetSparseElementsStorage()
				.GetNumElementsOfType(TNotNull<const UScriptStruct*>(FodderSparseFragment))), 0);
		AITEST_FALSE("The carrying entity's presence bits are expected to be cleared of the dying sparse element"
			, IntsArchetypeData.HasSparseElementForEntity(TNotNull<const UScriptStruct*>(FodderSparseFragment), Entity));
		AITEST_FALSE("The archetype-level sparse presence is expected to be rebuilt without the dying sparse element"
			, IntsArchetypeData.ContainsSparseElement(TNotNull<const UScriptStruct*>(FodderSparseFragment)));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityManagerUnload_PurgesSparseElements, "System.Mass.EntityManager.Unload.PurgesSparseElements");
#endif // WITH_MASSENTITY_DEBUG

/**
 * The reclaim interaction: an archetype the sweep empties is unreachable by hash, so its capacity is released outright
 * rather than retained as a drain - retained, it would push live archetypes' slack out of the reclaim budget, and
 * disabling reclaim would reserve it back to its peak.
 */
struct FEntityManagerUnload_DiscardsSweptArchetypeSlack : FEntityManagerUnloadTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		if (!ResolveFodderTypes())
		{
			return false;
		}

		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());

		FMassArchetypeCompositionDescriptor Composition;
		Composition.Add(TNotNull<const UScriptStruct*>(FodderFragment));
		Composition.Add(TNotNull<const UScriptStruct*>(FTestFragment_Int::StaticStruct()));
		const FMassArchetypeHandle MixedArchetype = EntityManager->CreateArchetype(Composition);
		FMassArchetypeData& MixedArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(MixedArchetype);
		TArray<FMassEntityHandle> Entities;
		// more than a chunk's worth, so the peak is one a refill would reserve back
		EntityManager->BatchCreateEntities(MixedArchetype, MixedArchetypeData.GetNumEntitiesPerChunk() * 2, Entities);

		AITEST_TRUE("The unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FodderPackage->GetFName()));

		AITEST_EQUAL("The swept archetype is expected to be emptied", MixedArchetypeData.GetNumEntities(), 0);
		AITEST_TRUE("The swept archetype's capacity is expected to be released", MixedArchetypeData.GetReclaimCount() > 0);
		// the migration target is live and still holds the entities, so nothing is retained at all
		AITEST_EQUAL("The reclaim list is expected to hold nothing for the swept archetype", EntityManager->GetRetainedArchetypeSlack(), int64(0));
		// zero peaks are what keep both a refill and a reclaim disable from reserving the capacity back
		AITEST_EQUAL("The swept archetype's entity peak is expected to be forgotten", MixedArchetypeData.GetPeakEntityCount(), 0);
		AITEST_EQUAL("The swept archetype's chunk peak is expected to be forgotten", MixedArchetypeData.GetPeakChunkCount(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityManagerUnload_DiscardsSweptArchetypeSlack, "System.Mass.EntityManager.Unload.DiscardsSweptArchetypeSlack");

/**
 * A self-perpetuating command chain outlasts the pre-sweep flush's iteration cap.
 * The sweep drops the remainder rather than leaving it to run after the dying types are gone.
 */
struct FEntityManagerUnload_DropsCommandsOutlastingTheFlush : FEntityManagerUnloadTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		if (!ResolveFodderTypes())
		{
			return false;
		}

		FMassArchetypeCompositionDescriptor Composition;
		Composition.Add(TNotNull<const UScriptStruct*>(FodderFragment));
		Composition.Add(TNotNull<const UScriptStruct*>(FTestFragment_Int::StaticStruct()));
		const FMassEntityHandle Entity = EntityManager->CreateEntity(EntityManager->CreateArchetype(Composition));

		int32 ChainLinksRun = 0;
		TFunction<void(FMassEntityManager&)> ChainLink;
		ChainLink = [&ChainLinksRun, &ChainLink](FMassEntityManager& Manager)
		{
			++ChainLinksRun;
			Manager.Defer().PushCommand<FMassDeferredSetCommand>(ChainLink);
		};
		EntityManager->Defer().PushCommand<FMassDeferredSetCommand>(ChainLink);

		GetTestRunner().AddExpectedErrorPlain(TEXT("commands still pending after the pre-sweep flush"), EAutomationExpectedErrorFlags::Contains, 1);
#if WITH_MASSENTITY_DEBUG
		// the flush's own report that it hit its iteration budget
		GetTestRunner().AddExpectedErrorPlain(TEXT("Reached the iteration limit"), EAutomationExpectedErrorFlags::Contains, 1);
#endif // WITH_MASSENTITY_DEBUG
		const bool bBroadcastRan = UnloadingModule::BroadcastUnloadFor(FodderPackage->GetFName());

		// neutralized before asserting: a surviving link captures this frame's locals by reference
		const bool bCommandsSurvived = EntityManager->Defer().HasPendingCommands();
		EntityManager->Defer().CancelCommands();

		AITEST_TRUE("The unload broadcast is expected to run", bBroadcastRan);
		AITEST_TRUE("The pre-sweep flush is expected to have run the chain", ChainLinksRun > 0);
		AITEST_FALSE("No command is expected to survive the sweep", bCommandsSurvived);
		AITEST_TRUE("The entity is expected to survive the sweep", EntityManager->IsEntityActive(Entity));
		const FMassElementBitSet& MigratedComposition = EntityManager->GetArchetypeForEntity(Entity).GetCompositionBitSetChecked();
		AITEST_FALSE("The sweep is expected to still migrate the entity off the dying fragment"
			, MigratedComposition.Contains(TNotNull<const UScriptStruct*>(FodderFragment)));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityManagerUnload_DropsCommandsOutlastingTheFlush, "System.Mass.EntityManager.Unload.DropsCommandsOutlastingTheFlush");

/**
 * The deferral path: a broadcast arriving inside a processing scope is vetoed at SafePoint and applies nothing.
 * The deferred sweep replays in full at the next FlushDeferredSweep call.
 * The flush is driven explicitly since command flushes never flush deferred sweeps,
 * only phase boundaries and the pre-GC backstop do.
 */
struct FEntityManagerUnload_DefersWhileProcessing : FEntityManagerUnloadTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		if (!ResolveFodderTypes())
		{
			return false;
		}

		FMassArchetypeCompositionDescriptor Composition;
		Composition.Add(TNotNull<const UScriptStruct*>(FodderFragment));
		Composition.Add(TNotNull<const UScriptStruct*>(FTestFragment_Int::StaticStruct()));
		const FMassArchetypeHandle MixedArchetype = EntityManager->CreateArchetype(Composition);
		const FMassEntityHandle Entity = EntityManager->CreateEntity(MixedArchetype);

		// observed inside the scope, asserted after the flush: an early return would leave the deferred event latched in the process-wide ledger
		bool bBroadcastRan = false;
		FMassArchetypeHandle ArchetypeWhileProcessing;
		{
			FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
			bBroadcastRan = UnloadingModule::BroadcastUnloadFor(FodderPackage->GetFName());
			ArchetypeWhileProcessing = EntityManager->GetArchetypeForEntity(Entity);
		}

		UE::Mass::ModuleElementLedger::FlushDeferredSweep();

		AITEST_TRUE("The unload broadcast is expected to run", bBroadcastRan);
		AITEST_EQUAL("The migration is expected to be deferred while a processing scope is open", ArchetypeWhileProcessing, MixedArchetype);

		AITEST_TRUE("The entity is expected to survive the deferred migration", EntityManager->IsEntityActive(Entity));
		AITEST_NOT_EQUAL("The deferred sweep is expected to have migrated the entity"
			, EntityManager->GetArchetypeForEntity(Entity), MixedArchetype);
		AITEST_FALSE("The migrated composition is expected to have dropped the dying fragment"
			, EntityManager->GetArchetypeForEntity(Entity).GetCompositionBitSetChecked().Contains(TNotNull<const UScriptStruct*>(FodderFragment)));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityManagerUnload_DefersWhileProcessing, "System.Mass.EntityManager.Unload.DefersWhileProcessing");

} // namespace FMassEntityManagerUnloadTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
