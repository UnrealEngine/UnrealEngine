// Copyright Epic Games, Inc. All Rights Reserved.

#include "AITestsCommon.h"
#include "Mass/Debugger.h"
#include "Mass/EntityManager.h"
#include "Mass/TestableEnsures.h"
#include "MassEntityTestTypes.h"

// not point in "parity testing" if there's only sequential Mass storage available
#if WITH_MASS_CONCURRENT_RESERVE

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassEntityStorageTest
{

enum class EEntityManagerMode : int32
{
	Sequential,
	Concurrent
};

struct FEntityStorageTestBase : FAITestBase
{
	enum EEntityOperation
	{
		Operation_IndividualReserve,
		Operation_BatchReserve,
		Operation_IndividualDestroy,
		Operation_BatchDestroy,

		OperationsCount,
	};

	TArray<TSharedPtr<FMassEntityManager>> EntityManagers;
	TArray<EEntityManagerMode> ManagersToCreate;
	const uint32 MaxConcurrentEntitiesPerPage = 0;
	const int32 TotalNumToReserve = 0;
	const int32 OperationsNumLimit = OperationsCount * 5;
	int32 NumToReserveInOneIteration = 0;
	int32 NumToReleaseInOneIteration = 0;
	FRandomStream RandomStream;

	FEntityStorageTestBase()
		// default setup: one sequential and one concurrent
		: ManagersToCreate({ EEntityManagerMode::Sequential, EEntityManagerMode::Concurrent })
		, MaxConcurrentEntitiesPerPage(FMassEntityManager_InitParams_Concurrent().MaxEntitiesPerPage)
		// note that MaxConcurrentEntitiesPerPage doesn't really have any meaning for Sequential storage, but it's
		// as good of a value to use for this test as any other
		, TotalNumToReserve(MaxConcurrentEntitiesPerPage * 3 / 2)
		, RandomStream(1)
	{
		NumToReserveInOneIteration = TotalNumToReserve / 10;
		NumToReleaseInOneIteration = TotalNumToReserve / 12;
	}

	void PerformOperation(const EEntityOperation CurrentOperation, TSharedPtr<FMassEntityManager>& EntityManager, TArray<FMassEntityHandle>& EntitiesReserved)
	{
		switch (CurrentOperation)
		{
		case Operation_IndividualReserve:
			for (int32 Counter = 0; Counter < NumToReserveInOneIteration; ++Counter)
			{
				EntitiesReserved.Add(EntityManager->ReserveEntity());
			}
			break;

		case Operation_BatchReserve:
			EntityManager->BatchReserveEntities(NumToReserveInOneIteration, EntitiesReserved);
			break;

		case Operation_IndividualDestroy:
		{
			const int32 NumToRelease = FMath::Min(NumToReleaseInOneIteration, EntitiesReserved.Num());
			for (int32 Counter = 0; Counter < NumToRelease; ++Counter)
			{
				const int32 Index = RandomStream.RandRange(0, EntitiesReserved.Num() - 1);
				EntityManager->ReleaseReservedEntity(EntitiesReserved[Index]);
				EntitiesReserved.RemoveAtSwap(Index, EAllowShrinking::No);
			}
		}
		break;

		case Operation_BatchDestroy:
		{
			const int32 NumToRelease = FMath::Min(NumToReleaseInOneIteration, EntitiesReserved.Num());
			TArray<FMassEntityHandle> EntitiesToDestroy;
			EntitiesToDestroy.Reserve(NumToRelease);
			for (int32 Counter = 0; Counter < NumToRelease; ++Counter)
			{
				const int32 Index = RandomStream.RandRange(0, EntitiesReserved.Num() - 1);
				EntitiesToDestroy.Add(EntitiesReserved[Index]);
				EntitiesReserved.RemoveAtSwap(Index, EAllowShrinking::No);
			}
			EntityManager->BatchDestroyEntities(EntitiesToDestroy);
		}
		break;
		}
	}

	virtual bool SetUp() override
	{
		int32 Index = 0;
		for (const EEntityManagerMode Mode : ManagersToCreate)
		{
			TSharedPtr<FMassEntityManager> LocalEntityManager = MakeShareable(new FMassEntityManager());
			LocalEntityManager->SetDebugName(FString::Printf(TEXT("TestEntityManager_%d"), Index));
			++Index;

			FMassEntityManagerStorageInitParams InitializationParams;
			if (Mode == EEntityManagerMode::Sequential)
			{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
				InitializationParams.Emplace<FMassEntityManager_InitParams_SingleThreaded>();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
			}
			else // Mode == EEntityManagerMode::Concurrent
			{
				InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
				InitializationParams.Get<FMassEntityManager_InitParams_Concurrent>().MaxEntitiesPerPage = MaxConcurrentEntitiesPerPage;
			}
			LocalEntityManager->Initialize(InitializationParams);

			EntityManagers.Add(LocalEntityManager);
		}
		
		return true;
	}

	/** 
	 * @return whether there are no duplicates. The return value matches the results produced by AITEST macros, 
	 * thus the seemingly reversed function's meaning
	 */
	bool ValidateUniqueAndValidEntities(TSharedPtr<FMassEntityManager>& EntityManager, TArrayView<FMassEntityHandle> ContainerToTest) const
	{
		ContainerToTest.Sort();
		for (int32 Index = ContainerToTest.Num() - 1; Index >= 0; --Index)
		{
			if (Index > 0)
			{
				AITEST_FALSE("Checking for duplicates", ContainerToTest[Index].Index == ContainerToTest[Index - 1].Index);
			}
			AITEST_TRUE("We expect every handle to be valid", EntityManager->IsEntityValid(ContainerToTest[Index]));
			AITEST_FALSE("None of the gathered entities is expected to have been built", EntityManager->IsEntityBuilt(ContainerToTest[Index]));
		}

		return true;
	}
};

struct FEntityStorageTest_SingleEntityParity : FEntityStorageTestBase
{	
	virtual bool InstantTest() override
	{
		//AITEST_TRUE("The reserved entity should be a valid entity", EntityManager->IsEntityValid(ReservedEntity));
		FMassEntityHandle ReservedEntitySequential = EntityManagers[int(EEntityManagerMode::Sequential)]->ReserveEntity();
		FMassEntityHandle ReservedEntityConcurrent = EntityManagers[int(EEntityManagerMode::Concurrent)]->ReserveEntity();
		AITEST_EQUAL("The reserved entities are expected to be the same, regardless of the storage type", ReservedEntitySequential, ReservedEntityConcurrent);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_SingleEntityParity, "System.Mass.Storage.SingleEntityParity");

/** This test base compares results of multiple calls to ReserveEntity and a single call to BatchReserveEntities */
struct FEntityStorageTest_ParityBase : FEntityStorageTestBase
{
	virtual bool InstantTest() override
	{
		const int32 NumToReserve = MaxConcurrentEntitiesPerPage * 3 / 2;

		TArray<FMassEntityHandle> EntitiesIndividual;
		for (int32 Index = 0; Index < NumToReserve; ++Index)
		{
			EntitiesIndividual.Add(EntityManagers[0]->ReserveEntity());
		}
		AITEST_EQUAL("The number of individually reserved entities should match the requested count", EntitiesIndividual.Num(), NumToReserve);

		TArray<FMassEntityHandle> EntitiesBatch;
		EntityManagers[1]->BatchReserveEntities(NumToReserve, EntitiesBatch);
		AITEST_EQUAL("The number of batch-reserved entities should match the requested count", EntitiesBatch.Num(), NumToReserve);

		for (int Index = 0; Index < NumToReserve; ++Index)
		{
			AITEST_EQUAL("The reserved entities are expected to be the same, regardless of the storage type", EntitiesIndividual[Index].Index, EntitiesBatch[Index].Index);
		}

		return true;
	}
};

struct FEntityStorageTest_ParitySequential : FEntityStorageTest_ParityBase
{
	FEntityStorageTest_ParitySequential()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Sequential, EEntityManagerMode::Sequential });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_ParitySequential, "System.Mass.Storage.Sequential.BatchParity");

struct FEntityStorageTest_ParityConcurrent : FEntityStorageTest_ParityBase
{
	FEntityStorageTest_ParityConcurrent()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Concurrent, EEntityManagerMode::Concurrent });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_ParityConcurrent, "System.Mass.Storage.Concurrent.BatchParity");

struct FEntityStorageTest_FreeListBase : FEntityStorageTestBase
{
	virtual bool InstantTest() override
	{
		// note that MaxConcurrentEntitiesPerPage doesn't really have any meaning for Sequential storage, but it's
		// as good of a value to use for this test as any other
		const int32 NumToReserve = MaxConcurrentEntitiesPerPage * 3 / 2;

		TArray<FMassEntityHandle> EntitiesBaseline;
		EntityManagers[0]->BatchReserveEntities(NumToReserve, EntitiesBaseline);

		TArray<FMassEntityHandle> EntitiesTestedBatch;
		// batch-reserving and batch-removing
		{
			EntityManagers[1]->BatchReserveEntities(NumToReserve, EntitiesTestedBatch);

			TArray<FMassEntityHandle> EntitiesToModify;
			EntitiesToModify.Reserve(EntitiesTestedBatch.Num() / 2);
			for (int32 Index = EntitiesTestedBatch.Num() - 1; Index >= 0; --Index)
			{
				if (EntitiesTestedBatch[Index].Index % 2)
				{
					EntitiesToModify.Add(EntitiesTestedBatch[Index]);
					EntitiesTestedBatch.RemoveAtSwap(Index, EAllowShrinking::No);
				}
			}
			const int32 EntitiesRemovedCount = EntitiesToModify.Num();
			EntityManagers[1]->BatchDestroyEntities(EntitiesToModify);
			EntitiesToModify.Reset();
			EntityManagers[1]->BatchReserveEntities(EntitiesRemovedCount, EntitiesToModify);
			AITEST_EQUAL("Reserving after removing should produce the expected number of entity handles", EntitiesToModify.Num(), EntitiesRemovedCount);

			EntitiesTestedBatch.Append(EntitiesToModify);
			AITEST_EQUAL("Entity handle arrays are expected to be of the same size", EntitiesTestedBatch.Num(), EntitiesBaseline.Num());
		}

		// batch-reserving and removing one-by-one
		TArray<FMassEntityHandle> EntitiesTestedIndividual;
		{
			EntityManagers[2]->BatchReserveEntities(NumToReserve, EntitiesTestedIndividual);

			for (int32 Index = EntitiesTestedIndividual.Num() - 1; Index >= 0; --Index)
			{
				if (RandomStream.FRand() >= 0.5)
				{
					EntityManagers[2]->ReleaseReservedEntity(EntitiesTestedIndividual[Index]);
					EntitiesTestedIndividual.RemoveAtSwap(Index, EAllowShrinking::No);
				}
			}

			EntityManagers[2]->BatchReserveEntities(NumToReserve - EntitiesTestedIndividual.Num(), EntitiesTestedIndividual);
			AITEST_EQUAL("Total number of entities reserved should be back to initial number", EntitiesTestedIndividual.Num(), NumToReserve);
		}

		EntitiesTestedIndividual.Sort();
		EntitiesTestedBatch.Sort();
		EntitiesBaseline.Sort();
		for (int32 Index = 0; Index < EntitiesTestedBatch.Num(); ++Index)
		{ 
			AITEST_EQUAL("All entries are expected to be equivalent A", EntitiesTestedBatch[Index].Index, EntitiesBaseline[Index].Index);
			AITEST_EQUAL("All entries are expected to be equivalent B", EntitiesTestedIndividual[Index].Index, EntitiesBaseline[Index].Index);
		}

		return true;
	}
};

struct FEntityStorageTest_FreeListSequential : FEntityStorageTest_FreeListBase
{
	FEntityStorageTest_FreeListSequential()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Sequential, EEntityManagerMode::Sequential, EEntityManagerMode::Sequential });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_FreeListSequential, "System.Mass.Storage.Sequential.FreeList");

struct FEntityStorageTest_FreeListConcurrent : FEntityStorageTest_FreeListBase
{
	FEntityStorageTest_FreeListConcurrent()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Concurrent, EEntityManagerMode::Concurrent, EEntityManagerMode::Concurrent });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_FreeListConcurrent, "System.Mass.Storage.Concurrent.FreeList");

//-----------------------------------------------------------------------------
// Special case that failed during development. 
// The free list was not being updated properly after removing entities so a sequence of add-remove-add-add 
// caused the last `add` to overlap with the last-but-one `add`
//-----------------------------------------------------------------------------
struct FEntityStorageTest_MultiReAddingBase : FEntityStorageTestBase
{
	virtual bool InstantTest() override
	{
		TSharedPtr<FMassEntityManager> EntityManager = EntityManagers[0];
		TArray<FMassEntityHandle> EntitiesReserved;

		PerformOperation(Operation_BatchReserve, EntityManager, EntitiesReserved);
		PerformOperation(Operation_BatchDestroy, EntityManager, EntitiesReserved);
		PerformOperation(Operation_BatchReserve, EntityManager, EntitiesReserved);
		AITEST_TRUE("Testing for duplicates after first readding", ValidateUniqueAndValidEntities(EntityManager, EntitiesReserved))

		PerformOperation(Operation_BatchReserve, EntityManager, EntitiesReserved);
		AITEST_TRUE("Testing for duplicates after n+1 readding", ValidateUniqueAndValidEntities(EntityManager, EntitiesReserved))

		return true;
	}
};

struct FEntityStorageTest_MultiReAddingSequential : FEntityStorageTest_MultiReAddingBase
{
	FEntityStorageTest_MultiReAddingSequential()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Sequential });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_MultiReAddingSequential, "System.Mass.Storage.Sequential.AddRemoveLoop");

struct FEntityStorageTest_MultiReAddingConcurrent : FEntityStorageTest_MultiReAddingBase
{
	FEntityStorageTest_MultiReAddingConcurrent()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Concurrent });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_MultiReAddingConcurrent, "System.Mass.Storage.Concurrent.AddRemoveLoop");

//-----------------------------------------------------------------------------
// catch-all test
//-----------------------------------------------------------------------------
struct FEntityStorageTest_MixedOperationsBase : FEntityStorageTestBase
{
	virtual bool InstantTest() override
	{
		TSharedPtr<FMassEntityManager> EntityManager = EntityManagers[0];

		TArray<int32> OperationsPerformed;
		TArray<FMassEntityHandle> EntitiesReserved;

		EEntityOperation CurrentOperation = Operation_BatchReserve;
		while (EntitiesReserved.Num() < TotalNumToReserve && OperationsPerformed.Num() < OperationsNumLimit)
		{
			PerformOperation(CurrentOperation, EntityManager, EntitiesReserved);
			const bool bValidColleciton = ValidateUniqueAndValidEntities(EntityManager, EntitiesReserved);
			AITEST_TRUE("Testing for duplicates", bValidColleciton);
			
			OperationsPerformed.Add(CurrentOperation);
			CurrentOperation = EEntityOperation(RandomStream.RandRange(0, 3));
		}

		return true;
	}
};

struct FEntityStorageTest_MixedOperationsSequential : FEntityStorageTest_MixedOperationsBase
{
	FEntityStorageTest_MixedOperationsSequential()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Sequential });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_MixedOperationsSequential, "System.Mass.Storage.Sequential.MixedOperations");

struct FEntityStorageTest_MixedOperationsConcurrent : FEntityStorageTest_MixedOperationsBase
{
	FEntityStorageTest_MixedOperationsConcurrent()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Concurrent });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_MixedOperationsConcurrent, "System.Mass.Storage.Concurrent.MixedOperations");

/**
 * Concurrent storage holds a bounded number of pages, and running out of them is a soft failure rather than a crash:
 * both the single and the batch reservation path report it instead of building at the reserved sentinel at index 0.
 * The storage here is deliberately tiny so that exhaustion is reachable from a test.
 */
struct FEntityStorageTest_ConcurrentExhaustion : FAITestBase
{
	static constexpr uint32 MaxEntitiesPerPage = 1 << 4;
	static constexpr uint32 MaxEntityCount = 1 << 6;
	/**
	 * A page is only accepted while (PageIndex + 1) * MaxEntitiesPerPage stays strictly below MaxEntityCount, so the
	 * final page's worth of indices is never handed out. Index 0 is the reserved sentinel, costing one more.
	 */
	static constexpr int32 ReservableCount = int32(MaxEntityCount - MaxEntitiesPerPage) - 1;

	TSharedPtr<FMassEntityManager> EntityManager;

	virtual bool SetUp() override
	{
		EntityManager = MakeShareable(new FMassEntityManager());
		EntityManager->SetDebugName(TEXT("TestEntityManager_Exhaustion"));

		FMassEntityManagerStorageInitParams InitializationParams;
		InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
		FMassEntityManager_InitParams_Concurrent& ConcurrentParams = InitializationParams.Get<FMassEntityManager_InitParams_Concurrent>();
		ConcurrentParams.MaxEntityCount = MaxEntityCount;
		ConcurrentParams.MaxEntitiesPerPage = MaxEntitiesPerPage;
		EntityManager->Initialize(InitializationParams);

		return true;
	}

	virtual bool InstantTest() override
	{
		// Exhaustion is reported through testable ensures. Registering the expected messages both keeps them from
		// failing the run and asserts that the reporting actually happens, with the exact number of occurrences.
		MASS_SCOPED_ENSURE_TEST(TEXT("Exhausted number of entities"), 3);
		MASS_SCOPED_ENSURE_TEST(TEXT("Failed to reserve an entity"), 2);
		MASS_SCOPED_ENSURE_TEST(TEXT("Failed to reserve 4 entities"), 1);

		for (int32 Index = 0; Index < ReservableCount; ++Index)
		{
			AITEST_TRUE("Every entity up to the storage limit is expected to be reserved", EntityManager->ReserveEntity().IsSet());
		}

		AITEST_FALSE("Reserving past the storage limit is expected to produce an unset handle", EntityManager->ReserveEntity().IsSet());

		TArray<FMassEntityHandle> BatchReserved;
		const TConstArrayView<FMassEntityHandle> BatchResult = EntityManager->BatchReserveEntities(4, BatchReserved);
		AITEST_EQUAL("Batch reserving past the storage limit is expected to produce no entities", BatchResult.Num(), 0);

		// The creation path has to refuse the unset reservation rather than building at the sentinel index.
		const FMassArchetypeHandle ArchetypeHandle = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });
		AITEST_FALSE("Creating an entity past the storage limit is expected to produce an unset handle"
			, EntityManager->CreateEntity(ArchetypeHandle).IsSet());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_ConcurrentExhaustion, "System.Mass.Storage.Concurrent.Exhaustion");

#if WITH_MASSENTITY_DEBUG
struct FEntityStorageTest_ConcurrentDataLayoutAssumptions : FAITestBase
{
	virtual bool InstantTest() override
	{
		const bool bAssumptionsValid = UE::Mass::FConcurrentEntityStorage::DebugAssumptionsSelfTest();
		AITEST_TRUE("Testing assumptions", bAssumptionsValid);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_ConcurrentDataLayoutAssumptions, "System.Mass.Storage.Concurrent.DataLayoutAssumptions");

/**
 * Reserves, creates and destroys entities across a page boundary and checks the storage stats after every step. The stats
 * derive the entity count from the slot and free slot counts, so this catches a storage change that breaks that math.
 */
struct FEntityStorageTest_StatsBase : FEntityStorageTestBase
{
	bool CheckInvariants(const UE::Mass::Debug::FEntityStorageStats& Stats) const
	{
		AITEST_TRUE("The allocated size is expected to cover every slot", Stats.AllocatedSize >= Stats.BytesPerEntity * Stats.SlotsCount);
		return true;
	}

	virtual bool InstantTest() override
	{
		FMassEntityManager& EntityManager = *EntityManagers[0];

		UE::Mass::Debug::FEntityStorageStats InitialStats;
		FMassDebugger::GetEntityStorageStats(EntityManager, InitialStats);
		AITEST_TRUE("Stats of a new storage", CheckInvariants(InitialStats));
		AITEST_EQUAL("A new storage is expected to hold no entities", InitialStats.EntitiesCount, 0);

		// More than a page, so the concurrent storage adds a page along the way.
		const int32 NumToReserve = TotalNumToReserve;
		TArray<FMassEntityHandle> Entities;
		EntityManager.BatchReserveEntities(NumToReserve, Entities);

		UE::Mass::Debug::FEntityStorageStats ReservedStats;
		FMassDebugger::GetEntityStorageStats(EntityManager, ReservedStats);
		AITEST_TRUE("Stats after reserving", CheckInvariants(ReservedStats));
		AITEST_EQUAL("Reserving is expected to add to the entities", ReservedStats.EntitiesCount, NumToReserve);
		AITEST_EQUAL("Reserved entities are expected to count as reserved", ReservedStats.ReservedEntitiesCount, NumToReserve);
		AITEST_EQUAL("Reserving is expected to create no entities", ReservedStats.CreatedEntitiesCount, 0);

		const int32 NumToCreate = NumToReserve / 3;
		const FMassArchetypeHandle ArchetypeHandle = EntityManager.CreateArchetype({ FTestFragment_Int::StaticStruct() });
		for (int32 Index = 0; Index < NumToCreate; ++Index)
		{
			EntityManager.BuildEntity(Entities[Index], ArchetypeHandle);
		}

		UE::Mass::Debug::FEntityStorageStats CreatedStats;
		FMassDebugger::GetEntityStorageStats(EntityManager, CreatedStats);
		AITEST_TRUE("Stats after creating", CheckInvariants(CreatedStats));
		AITEST_EQUAL("Creating reserved entities is expected to keep the entity count", CreatedStats.EntitiesCount, NumToReserve);
		AITEST_EQUAL("Created entities are expected to count as created", CreatedStats.CreatedEntitiesCount, NumToCreate);
		AITEST_EQUAL("Created entities are expected to no longer count as reserved"
			, CreatedStats.ReservedEntitiesCount, NumToReserve - NumToCreate);
		AITEST_EQUAL("Creating is expected to keep the free slots", CreatedStats.FreeSlotsCount, ReservedStats.FreeSlotsCount);

		// Every second entity, so both created and reserved ones go.
		TArray<FMassEntityHandle> EntitiesToDestroy;
		int32 NumCreatedToDestroy = 0;
		for (int32 Index = 0; Index < Entities.Num(); Index += 2)
		{
			EntitiesToDestroy.Add(Entities[Index]);
			NumCreatedToDestroy += Index < NumToCreate ? 1 : 0;
		}
		EntityManager.BatchDestroyEntities(EntitiesToDestroy);

		UE::Mass::Debug::FEntityStorageStats DestroyedStats;
		FMassDebugger::GetEntityStorageStats(EntityManager, DestroyedStats);
		AITEST_TRUE("Stats after destroying", CheckInvariants(DestroyedStats));
		AITEST_EQUAL("Destroying is expected to remove from the entities"
			, DestroyedStats.EntitiesCount, NumToReserve - EntitiesToDestroy.Num());
		AITEST_EQUAL("Destroyed created entities are expected to no longer count as created"
			, DestroyedStats.CreatedEntitiesCount, NumToCreate - NumCreatedToDestroy);
		AITEST_EQUAL("Destroyed entities are expected to go back to the free slots"
			, DestroyedStats.FreeSlotsCount, CreatedStats.FreeSlotsCount + EntitiesToDestroy.Num());
		AITEST_EQUAL("Destroying is expected to keep the slots", DestroyedStats.SlotsCount, CreatedStats.SlotsCount);

		return true;
	}
};

struct FEntityStorageTest_StatsSequential : FEntityStorageTest_StatsBase
{
	FEntityStorageTest_StatsSequential()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Sequential });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_StatsSequential, "System.Mass.Storage.Sequential.Stats");

struct FEntityStorageTest_StatsConcurrent : FEntityStorageTest_StatsBase
{
	FEntityStorageTest_StatsConcurrent()
	{
		ManagersToCreate = TArray<EEntityManagerMode>({ EEntityManagerMode::Concurrent });
	}
};
IMPLEMENT_AI_INSTANT_TEST(FEntityStorageTest_StatsConcurrent, "System.Mass.Storage.Concurrent.Stats");
#endif // WITH_MASSENTITY_DEBUG
} // FMassEntityTestTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE

#endif // WITH_MASS_CONCURRENT_RESERVE