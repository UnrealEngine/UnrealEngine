// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "Mass/Debugger.h"

#include "TestMacros/Assertions.h"

#if WITH_MASS_CONCURRENT_RESERVE


UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

enum class EEntityManagerMode : int32
{
	Sequential,
	Concurrent
};

//-----------------------------------------------------------------------------
// Helper fixture for storage parity tests
//-----------------------------------------------------------------------------
struct FEntityStorageFixture
{
	TArray<TSharedPtr<FMassEntityManager>> EntityManagers;
	TArray<EEntityManagerMode> ManagersToCreate;
	const uint32 MaxConcurrentEntitiesPerPage = 0;
	const int32 TotalNumToReserve = 0;

	enum EEntityOperation
	{
		Operation_IndividualReserve,
		Operation_BatchReserve,
		Operation_IndividualDestroy,
		Operation_BatchDestroy,
		OperationsCount,
	};
	const int32 OperationsNumLimit = OperationsCount * 5;
	int32 NumToReserveInOneIteration = 0;
	int32 NumToReleaseInOneIteration = 0;
	FRandomStream RandomStream;

	FEntityStorageFixture()
		: ManagersToCreate({ EEntityManagerMode::Sequential, EEntityManagerMode::Concurrent })
		, MaxConcurrentEntitiesPerPage(FMassEntityManager_InitParams_Concurrent().MaxEntitiesPerPage)
		, TotalNumToReserve(MaxConcurrentEntitiesPerPage * 3 / 2)
		, RandomStream(1)
	{
		NumToReserveInOneIteration = TotalNumToReserve / 10;
		NumToReleaseInOneIteration = TotalNumToReserve / 12;
		Initialize();
	}

	explicit FEntityStorageFixture(TArray<EEntityManagerMode> InModes)
		: ManagersToCreate(MoveTemp(InModes))
		, MaxConcurrentEntitiesPerPage(FMassEntityManager_InitParams_Concurrent().MaxEntitiesPerPage)
		, TotalNumToReserve(MaxConcurrentEntitiesPerPage * 3 / 2)
		, RandomStream(1)
	{
		NumToReserveInOneIteration = TotalNumToReserve / 10;
		NumToReleaseInOneIteration = TotalNumToReserve / 12;
		Initialize();
	}

	void Initialize()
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
			else
			{
				InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
				InitializationParams.Get<FMassEntityManager_InitParams_Concurrent>().MaxEntitiesPerPage = MaxConcurrentEntitiesPerPage;
			}
			LocalEntityManager->Initialize(InitializationParams);
			EntityManagers.Add(LocalEntityManager);
		}
	}

	~FEntityStorageFixture()
	{
		for (TSharedPtr<FMassEntityManager>& LocalEntityManager : EntityManagers)
		{
			LocalEntityManager->Deinitialize();
		}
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
				const int32 Idx = RandomStream.RandRange(0, EntitiesReserved.Num() - 1);
				EntityManager->ReleaseReservedEntity(EntitiesReserved[Idx]);
				EntitiesReserved.RemoveAtSwap(Idx, EAllowShrinking::No);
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
				const int32 Idx = RandomStream.RandRange(0, EntitiesReserved.Num() - 1);
				EntitiesToDestroy.Add(EntitiesReserved[Idx]);
				EntitiesReserved.RemoveAtSwap(Idx, EAllowShrinking::No);
			}
			EntityManager->BatchDestroyEntities(EntitiesToDestroy);
		}
		break;
		}
	}

	bool ValidateUniqueAndValidEntities(TSharedPtr<FMassEntityManager>& EntityManager, TConstArrayView<FMassEntityHandle> ContainerToTest) const
	{
		TArray<FMassEntityHandle> Sorted;
		Sorted.Append(ContainerToTest.GetData(), ContainerToTest.Num());
		Sorted.Sort();
		for (int32 Index = Sorted.Num() - 1; Index >= 0; --Index)
		{
			if (Index > 0 && Sorted[Index].Index == Sorted[Index - 1].Index)
			{
				return false;
			}
			if (!EntityManager->IsEntityValid(Sorted[Index]))
			{
				return false;
			}
			if (EntityManager->IsEntityBuilt(Sorted[Index]))
			{
				return false;
			}
		}
		return true;
	}
};

TEST_CASE("Mass::Storage::SingleEntityParity", "[Mass][Storage]")
{
	FEntityStorageFixture Fixture;
	FMassEntityHandle ReservedEntitySequential = Fixture.EntityManagers[static_cast<int32>(EEntityManagerMode::Sequential)]->ReserveEntity();
	FMassEntityHandle ReservedEntityConcurrent = Fixture.EntityManagers[static_cast<int32>(EEntityManagerMode::Concurrent)]->ReserveEntity();
	CHECK(ReservedEntitySequential == ReservedEntityConcurrent);
}

TEST_CASE("Mass::Storage::Sequential::BatchParity", "[Mass][Storage][Sequential]")
{
	FEntityStorageFixture Fixture({ EEntityManagerMode::Sequential, EEntityManagerMode::Sequential });
	const int32 NumToReserve = Fixture.MaxConcurrentEntitiesPerPage * 3 / 2;

	TArray<FMassEntityHandle> EntitiesIndividual;
	for (int32 Index = 0; Index < NumToReserve; ++Index)
	{
		EntitiesIndividual.Add(Fixture.EntityManagers[0]->ReserveEntity());
	}
	CHECK(EntitiesIndividual.Num() == NumToReserve);

	TArray<FMassEntityHandle> EntitiesBatch;
	Fixture.EntityManagers[1]->BatchReserveEntities(NumToReserve, EntitiesBatch);
	CHECK(EntitiesBatch.Num() == NumToReserve);

	for (int32 Index = 0; Index < NumToReserve; ++Index)
	{
		CHECK(EntitiesIndividual[Index].Index == EntitiesBatch[Index].Index);
	}
}

TEST_CASE("Mass::Storage::Concurrent::BatchParity", "[Mass][Storage][Concurrent]")
{
	FEntityStorageFixture Fixture({ EEntityManagerMode::Concurrent, EEntityManagerMode::Concurrent });
	const int32 NumToReserve = Fixture.MaxConcurrentEntitiesPerPage * 3 / 2;

	TArray<FMassEntityHandle> EntitiesIndividual;
	for (int32 Index = 0; Index < NumToReserve; ++Index)
	{
		EntitiesIndividual.Add(Fixture.EntityManagers[0]->ReserveEntity());
	}
	CHECK(EntitiesIndividual.Num() == NumToReserve);

	TArray<FMassEntityHandle> EntitiesBatch;
	Fixture.EntityManagers[1]->BatchReserveEntities(NumToReserve, EntitiesBatch);
	CHECK(EntitiesBatch.Num() == NumToReserve);

	for (int32 Index = 0; Index < NumToReserve; ++Index)
	{
		CHECK(EntitiesIndividual[Index].Index == EntitiesBatch[Index].Index);
	}
}

TEST_CASE("Mass::Storage::Sequential::FreeList", "[Mass][Storage][Sequential]")
{
	FEntityStorageFixture Fixture({ EEntityManagerMode::Sequential, EEntityManagerMode::Sequential, EEntityManagerMode::Sequential });
	const int32 NumToReserve = Fixture.MaxConcurrentEntitiesPerPage * 3 / 2;

	TArray<FMassEntityHandle> EntitiesBaseline;
	Fixture.EntityManagers[0]->BatchReserveEntities(NumToReserve, EntitiesBaseline);

	// batch-reserving and batch-removing
	TArray<FMassEntityHandle> EntitiesTestedBatch;
	{
		Fixture.EntityManagers[1]->BatchReserveEntities(NumToReserve, EntitiesTestedBatch);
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
		Fixture.EntityManagers[1]->BatchDestroyEntities(EntitiesToModify);
		EntitiesToModify.Reset();
		Fixture.EntityManagers[1]->BatchReserveEntities(EntitiesRemovedCount, EntitiesToModify);
		CHECK(EntitiesToModify.Num() == EntitiesRemovedCount);
		EntitiesTestedBatch.Append(EntitiesToModify);
		CHECK(EntitiesTestedBatch.Num() == EntitiesBaseline.Num());
	}

	// batch-reserving and removing one-by-one
	TArray<FMassEntityHandle> EntitiesTestedIndividual;
	{
		Fixture.EntityManagers[2]->BatchReserveEntities(NumToReserve, EntitiesTestedIndividual);
		for (int32 Index = EntitiesTestedIndividual.Num() - 1; Index >= 0; --Index)
		{
			if (Fixture.RandomStream.FRand() >= 0.5)
			{
				Fixture.EntityManagers[2]->ReleaseReservedEntity(EntitiesTestedIndividual[Index]);
				EntitiesTestedIndividual.RemoveAtSwap(Index, EAllowShrinking::No);
			}
		}
		Fixture.EntityManagers[2]->BatchReserveEntities(NumToReserve - EntitiesTestedIndividual.Num(), EntitiesTestedIndividual);
		CHECK(EntitiesTestedIndividual.Num() == NumToReserve);
	}

	EntitiesTestedIndividual.Sort();
	EntitiesTestedBatch.Sort();
	EntitiesBaseline.Sort();
	for (int32 Index = 0; Index < EntitiesTestedBatch.Num(); ++Index)
	{
		CHECK(EntitiesTestedBatch[Index].Index == EntitiesBaseline[Index].Index);
		CHECK(EntitiesTestedIndividual[Index].Index == EntitiesBaseline[Index].Index);
	}
}

TEST_CASE("Mass::Storage::Concurrent::FreeList", "[Mass][Storage][Concurrent]")
{
	FEntityStorageFixture Fixture({ EEntityManagerMode::Concurrent, EEntityManagerMode::Concurrent, EEntityManagerMode::Concurrent });
	const int32 NumToReserve = Fixture.MaxConcurrentEntitiesPerPage * 3 / 2;

	TArray<FMassEntityHandle> EntitiesBaseline;
	Fixture.EntityManagers[0]->BatchReserveEntities(NumToReserve, EntitiesBaseline);

	TArray<FMassEntityHandle> EntitiesTestedBatch;
	{
		Fixture.EntityManagers[1]->BatchReserveEntities(NumToReserve, EntitiesTestedBatch);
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
		Fixture.EntityManagers[1]->BatchDestroyEntities(EntitiesToModify);
		EntitiesToModify.Reset();
		Fixture.EntityManagers[1]->BatchReserveEntities(EntitiesRemovedCount, EntitiesToModify);
		CHECK(EntitiesToModify.Num() == EntitiesRemovedCount);
		EntitiesTestedBatch.Append(EntitiesToModify);
		CHECK(EntitiesTestedBatch.Num() == EntitiesBaseline.Num());
	}

	TArray<FMassEntityHandle> EntitiesTestedIndividual;
	{
		Fixture.EntityManagers[2]->BatchReserveEntities(NumToReserve, EntitiesTestedIndividual);
		for (int32 Index = EntitiesTestedIndividual.Num() - 1; Index >= 0; --Index)
		{
			if (Fixture.RandomStream.FRand() >= 0.5)
			{
				Fixture.EntityManagers[2]->ReleaseReservedEntity(EntitiesTestedIndividual[Index]);
				EntitiesTestedIndividual.RemoveAtSwap(Index, EAllowShrinking::No);
			}
		}
		Fixture.EntityManagers[2]->BatchReserveEntities(NumToReserve - EntitiesTestedIndividual.Num(), EntitiesTestedIndividual);
		CHECK(EntitiesTestedIndividual.Num() == NumToReserve);
	}

	EntitiesTestedIndividual.Sort();
	EntitiesTestedBatch.Sort();
	EntitiesBaseline.Sort();
	for (int32 Index = 0; Index < EntitiesTestedBatch.Num(); ++Index)
	{
		CHECK(EntitiesTestedBatch[Index].Index == EntitiesBaseline[Index].Index);
		CHECK(EntitiesTestedIndividual[Index].Index == EntitiesBaseline[Index].Index);
	}
}

TEST_CASE("Mass::Storage::Sequential::AddRemoveLoop", "[Mass][Storage][Sequential]")
{
	FEntityStorageFixture Fixture({ EEntityManagerMode::Sequential });
	TSharedPtr<FMassEntityManager> EM = Fixture.EntityManagers[0];
	TArray<FMassEntityHandle> EntitiesReserved;

	Fixture.PerformOperation(FEntityStorageFixture::Operation_BatchReserve, EM, EntitiesReserved);
	Fixture.PerformOperation(FEntityStorageFixture::Operation_BatchDestroy, EM, EntitiesReserved);
	Fixture.PerformOperation(FEntityStorageFixture::Operation_BatchReserve, EM, EntitiesReserved);
	CHECK(Fixture.ValidateUniqueAndValidEntities(EM, EntitiesReserved));

	Fixture.PerformOperation(FEntityStorageFixture::Operation_BatchReserve, EM, EntitiesReserved);
	CHECK(Fixture.ValidateUniqueAndValidEntities(EM, EntitiesReserved));
}

TEST_CASE("Mass::Storage::Concurrent::AddRemoveLoop", "[Mass][Storage][Concurrent]")
{
	FEntityStorageFixture Fixture({ EEntityManagerMode::Concurrent });
	TSharedPtr<FMassEntityManager> EM = Fixture.EntityManagers[0];
	TArray<FMassEntityHandle> EntitiesReserved;

	Fixture.PerformOperation(FEntityStorageFixture::Operation_BatchReserve, EM, EntitiesReserved);
	Fixture.PerformOperation(FEntityStorageFixture::Operation_BatchDestroy, EM, EntitiesReserved);
	Fixture.PerformOperation(FEntityStorageFixture::Operation_BatchReserve, EM, EntitiesReserved);
	CHECK(Fixture.ValidateUniqueAndValidEntities(EM, EntitiesReserved));

	Fixture.PerformOperation(FEntityStorageFixture::Operation_BatchReserve, EM, EntitiesReserved);
	CHECK(Fixture.ValidateUniqueAndValidEntities(EM, EntitiesReserved));
}

TEST_CASE("Mass::Storage::Sequential::MixedOperations", "[Mass][Storage][Sequential]")
{
	FEntityStorageFixture Fixture({ EEntityManagerMode::Sequential });
	TSharedPtr<FMassEntityManager> EM = Fixture.EntityManagers[0];

	TArray<FMassEntityHandle> EntitiesReserved;
	FEntityStorageFixture::EEntityOperation CurrentOperation = FEntityStorageFixture::Operation_BatchReserve;
	int32 OpsCount = 0;
	while (EntitiesReserved.Num() < Fixture.TotalNumToReserve && OpsCount < Fixture.OperationsNumLimit)
	{
		Fixture.PerformOperation(CurrentOperation, EM, EntitiesReserved);
		CHECK(Fixture.ValidateUniqueAndValidEntities(EM, EntitiesReserved));
		++OpsCount;
		CurrentOperation = FEntityStorageFixture::EEntityOperation(Fixture.RandomStream.RandRange(0, 3));
	}
}

TEST_CASE("Mass::Storage::Concurrent::MixedOperations", "[Mass][Storage][Concurrent]")
{
	FEntityStorageFixture Fixture({ EEntityManagerMode::Concurrent });
	TSharedPtr<FMassEntityManager> EM = Fixture.EntityManagers[0];

	TArray<FMassEntityHandle> EntitiesReserved;
	FEntityStorageFixture::EEntityOperation CurrentOperation = FEntityStorageFixture::Operation_BatchReserve;
	int32 OpsCount = 0;
	while (EntitiesReserved.Num() < Fixture.TotalNumToReserve && OpsCount < Fixture.OperationsNumLimit)
	{
		Fixture.PerformOperation(CurrentOperation, EM, EntitiesReserved);
		CHECK(Fixture.ValidateUniqueAndValidEntities(EM, EntitiesReserved));
		++OpsCount;
		CurrentOperation = FEntityStorageFixture::EEntityOperation(Fixture.RandomStream.RandRange(0, 3));
	}
}

TEST_CASE("Mass::Storage::Concurrent::Exhaustion", "[Mass][Storage][Concurrent]")
{
	constexpr uint32 MaxEntitiesPerPage = 1 << 4;
	constexpr uint32 MaxEntityCount = 1 << 6;
	// A page is only accepted while (PageIndex + 1) * MaxEntitiesPerPage stays strictly below MaxEntityCount, so the
	// last page is unreachable, and index 0 is the reserved invalid handle.
	constexpr int32 ReservableCount = int32(MaxEntityCount - MaxEntitiesPerPage) - 1;

	const TSharedRef<FMassEntityManager> EntityManager = MakeShareable(new FMassEntityManager());
	EntityManager->SetDebugName(TEXT("TestEntityManager_Exhaustion"));

	FMassEntityManagerStorageInitParams InitializationParams;
	InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
	FMassEntityManager_InitParams_Concurrent& ConcurrentParams = InitializationParams.Get<FMassEntityManager_InitParams_Concurrent>();
	ConcurrentParams.MaxEntityCount = MaxEntityCount;
	ConcurrentParams.MaxEntitiesPerPage = MaxEntitiesPerPage;
	EntityManager->Initialize(InitializationParams);

	for (int32 Index = 0; Index < ReservableCount; ++Index)
	{
		INFO("Every entity up to the storage limit is expected to be reserved");
		CHECK(EntityManager->ReserveEntity().IsSet());
	}

	{
		// Exhaustion is reported through testableEnsureMsgf, which recovers on its return value, so the refusals
		// below happen with or without the automation suite's counter. The scope only absorbs the ensures; the
		// automation twin pins their exact messages and counts, which one-shot ensureMsgf makes unassertable here.
		FEnsureScope EnsureScope;

		INFO("Reserving past the storage limit is expected to produce an unset handle");
		CHECK_FALSE(EntityManager->ReserveEntity().IsSet());

		TArray<FMassEntityHandle> BatchReserved;
		const TConstArrayView<FMassEntityHandle> BatchResult = EntityManager->BatchReserveEntities(4, BatchReserved);
		INFO("Batch reserving past the storage limit is expected to produce no entities");
		CHECK(BatchResult.Num() == 0);

		// The creation path has to refuse the unset reservation rather than building at the sentinel index.
		const FMassArchetypeHandle ArchetypeHandle = EntityManager->CreateArchetype({ FTestFragment_Int::StaticStruct() });
		INFO("Creating an entity past the storage limit is expected to produce an unset handle");
		CHECK_FALSE(EntityManager->CreateEntity(ArchetypeHandle).IsSet());
	}

	EntityManager->Deinitialize();
}

#if WITH_MASSENTITY_DEBUG
TEST_CASE("Mass::Storage::Concurrent::DataLayoutAssumptions", "[Mass][Storage][Concurrent][Debug]")
{
	const bool bAssumptionsValid = UE::Mass::FConcurrentEntityStorage::DebugAssumptionsSelfTest();
	CHECK(bAssumptionsValid);
}

static void CheckEntityStorageStatsInvariants(const UE::Mass::Debug::FEntityStorageStats& Stats)
{
	CHECK(Stats.AllocatedSize >= Stats.BytesPerEntity * Stats.SlotsCount);
}

/**
 * Reserves, creates and destroys entities across a page boundary and checks the storage stats after every step. The stats
 * derive the entity count from the slot and free slot counts, so this catches a storage change that breaks that math.
 */
static void RunEntityStorageStatsTest(const EEntityManagerMode Mode)
{
	FEntityStorageFixture Fixture({ Mode });
	FMassEntityManager& EntityManager = *Fixture.EntityManagers[0];

	UE::Mass::Debug::FEntityStorageStats InitialStats;
	FMassDebugger::GetEntityStorageStats(EntityManager, InitialStats);
	CheckEntityStorageStatsInvariants(InitialStats);
	CHECK(InitialStats.EntitiesCount == 0);

	// More than a page, so the concurrent storage adds a page along the way.
	const int32 NumToReserve = Fixture.TotalNumToReserve;
	TArray<FMassEntityHandle> Entities;
	EntityManager.BatchReserveEntities(NumToReserve, Entities);

	UE::Mass::Debug::FEntityStorageStats ReservedStats;
	FMassDebugger::GetEntityStorageStats(EntityManager, ReservedStats);
	CheckEntityStorageStatsInvariants(ReservedStats);
	CHECK(ReservedStats.EntitiesCount == NumToReserve);
	CHECK(ReservedStats.ReservedEntitiesCount == NumToReserve);
	CHECK(ReservedStats.CreatedEntitiesCount == 0);

	const int32 NumToCreate = NumToReserve / 3;
	const FMassArchetypeHandle ArchetypeHandle = EntityManager.CreateArchetype({ FTestFragment_Int::StaticStruct() });
	for (int32 Index = 0; Index < NumToCreate; ++Index)
	{
		EntityManager.BuildEntity(Entities[Index], ArchetypeHandle);
	}

	UE::Mass::Debug::FEntityStorageStats CreatedStats;
	FMassDebugger::GetEntityStorageStats(EntityManager, CreatedStats);
	CheckEntityStorageStatsInvariants(CreatedStats);
	CHECK(CreatedStats.EntitiesCount == NumToReserve);
	CHECK(CreatedStats.CreatedEntitiesCount == NumToCreate);
	CHECK(CreatedStats.ReservedEntitiesCount == NumToReserve - NumToCreate);
	CHECK(CreatedStats.FreeSlotsCount == ReservedStats.FreeSlotsCount);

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
	CheckEntityStorageStatsInvariants(DestroyedStats);
	CHECK(DestroyedStats.EntitiesCount == NumToReserve - EntitiesToDestroy.Num());
	CHECK(DestroyedStats.CreatedEntitiesCount == NumToCreate - NumCreatedToDestroy);
	CHECK(DestroyedStats.FreeSlotsCount == CreatedStats.FreeSlotsCount + EntitiesToDestroy.Num());
	CHECK(DestroyedStats.SlotsCount == CreatedStats.SlotsCount);
}

TEST_CASE("Mass::Storage::Sequential::Stats", "[Mass][Storage][Sequential][Debug]")
{
	RunEntityStorageStatsTest(EEntityManagerMode::Sequential);
}

TEST_CASE("Mass::Storage::Concurrent::Stats", "[Mass][Storage][Concurrent][Debug]")
{
	RunEntityStorageStatsTest(EEntityManagerMode::Concurrent);
}

//-----------------------------------------------------------------------------
// FConcurrentEntityStorage handle contract
// Generation wrap is not exercised: reaching it takes 2^29 acquire and release cycles of one slot.
// Its arithmetic is pinned by the static_asserts in FConcurrentEntityStorage::FEntityData::MarkAcquired.
//-----------------------------------------------------------------------------
#if DO_ENSURE
struct FConcurrentStorageContractFixture
{
	static constexpr uint32 MaxEntitiesPerPage = 1 << 4;
	static constexpr uint32 MaxEntityCount = 1 << 8;
	static constexpr const TCHAR* UnallocatedMatchEnsureText = TEXT("matches the generation of a slot that is not allocated");

	const TSharedRef<FMassEntityManager> EntityManager = MakeShareable(new FMassEntityManager());

	FConcurrentStorageContractFixture()
	{
		EntityManager->SetDebugName(TEXT("TestEntityManager_HandleContract"));

		FMassEntityManagerStorageInitParams InitializationParams;
		InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
		FMassEntityManager_InitParams_Concurrent& ConcurrentParams = InitializationParams.Get<FMassEntityManager_InitParams_Concurrent>();
		ConcurrentParams.MaxEntityCount = MaxEntityCount;
		ConcurrentParams.MaxEntitiesPerPage = MaxEntitiesPerPage;
		EntityManager->Initialize(InitializationParams);
	}

	~FConcurrentStorageContractFixture()
	{
		EntityManager->Deinitialize();
	}

	UE::Mass::IEntityStorageInterface& GetStorage()
	{
		return EntityManager->DebugGetEntityStorageInterface();
	}
};

TEST_CASE_METHOD(FConcurrentStorageContractFixture, "Mass::Storage::Concurrent::ForgedHandleOnNeverAcquiredSlot"
	, "[Mass][Storage][Concurrent][Debug]")
{
	UE::Mass::IEntityStorageInterface& Storage = GetStorage();

	const FMassEntityHandle Issued = Storage.AcquireOne();
	// a failed first acquire publishes no page, and the lookups below dereference it
	REQUIRE(Issued.IsSet());
	// the next index of the page Issued published, which the storage has not handed out yet
	const FMassEntityHandle Forged(Issued.Index + 1, 0);
	// GetEntityState does not bounds-check the index against the published pages
	REQUIRE(Forged.Index < static_cast<int32>(MaxEntitiesPerPage));
	CHECK(Storage.GetEntityState(Forged.Index) == UE::Mass::IEntityStorageInterface::EEntityState::Free);

	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(UnallocatedMatchEnsureText));
		INFO("The forged handle is expected to be reported invalid");
		CHECK_FALSE(Storage.IsValidHandle(Forged));
		INFO("IsValidHandle is expected to report the match on a slot that is not allocated");
		CHECK(EnsureScope.GetCount() == 1);
	}
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(UnallocatedMatchEnsureText));
		const int32 FreeSizeBefore = Storage.ComputeFreeSize();
		INFO("The forged handle is expected to be skipped");
		CHECK(Storage.ReleaseOne(Forged) == 0);
		INFO("Release is expected to report the match on a slot that is not allocated");
		CHECK(EnsureScope.GetCount() == 1);
		INFO("The free list is expected to be unchanged by the skipped release");
		CHECK(Storage.ComputeFreeSize() == FreeSizeBefore);
	}
	{
		// a free list holding the forged index twice hands it out twice
		const FMassEntityHandle First = Storage.AcquireOne();
		const FMassEntityHandle Second = Storage.AcquireOne();
		INFO("The skipped release is expected to leave the free list without a duplicate index");
		CHECK(First.Index != Second.Index);
	}
}

TEST_CASE_METHOD(FConcurrentStorageContractFixture, "Mass::Storage::Concurrent::ForgedHandleOnReleasedSlot", "[Mass][Storage][Concurrent][Debug]")
{
	UE::Mass::IEntityStorageInterface& Storage = GetStorage();

	const FMassEntityHandle Issued = Storage.AcquireOne();
	// GetSerialNumber does not bounds-check the index, and an unset handle names the sentinel
	REQUIRE(Issued.IsSet());
	CHECK(Storage.ReleaseOne(Issued) == 1);
	// the generation the release left in the slot, which no issued handle carries
	const FMassEntityHandle Forged(Issued.Index, Storage.GetSerialNumber(Issued.Index));
	CHECK(Forged.SerialNumber != Issued.SerialNumber);

	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(UnallocatedMatchEnsureText));
		INFO("The released handle is expected to be rejected");
		CHECK_FALSE(Storage.IsValidHandle(Issued));
		INFO("A released handle is in contract and is expected to raise no diagnostic");
		CHECK(EnsureScope.GetCount() == 0);
	}
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(UnallocatedMatchEnsureText));
		INFO("The forged handle is expected to be reported invalid");
		CHECK_FALSE(Storage.IsValidHandle(Forged));
		INFO("IsValidHandle is expected to report the match on a slot that is not allocated");
		CHECK(EnsureScope.GetCount() == 1);
	}
	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(UnallocatedMatchEnsureText));
		const int32 FreeSizeBefore = Storage.ComputeFreeSize();
		INFO("The forged handle is expected to be skipped");
		CHECK(Storage.ReleaseOne(Forged) == 0);
		INFO("Release is expected to report the match on a slot that is not allocated");
		CHECK(EnsureScope.GetCount() == 1);
		INFO("The free list is expected to be unchanged by the skipped release");
		CHECK(Storage.ComputeFreeSize() == FreeSizeBefore);
	}
	{
		// a free list holding the forged index twice hands it out twice
		const FMassEntityHandle First = Storage.AcquireOne();
		const FMassEntityHandle Second = Storage.AcquireOne();
		INFO("The skipped release is expected to leave the free list without a duplicate index");
		CHECK(First.Index != Second.Index);
	}
}

TEST_CASE_METHOD(FConcurrentStorageContractFixture, "Mass::Storage::Concurrent::ForceReleaseOfReleasedSlot", "[Mass][Storage][Concurrent][Debug]")
{
	UE::Mass::IEntityStorageInterface& Storage = GetStorage();

	const FMassEntityHandle Issued = Storage.AcquireOne();
	CHECK(Issued.IsSet());
	CHECK(Storage.ForceReleaseOne(Issued) == 1);

	{
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("ForceRelease callers guarantee every handle names an allocated slot")));
		const int32 FreeSizeBefore = Storage.ComputeFreeSize();
		INFO("The slot that is not allocated is expected to be skipped");
		CHECK(Storage.ForceReleaseOne(Issued) == 0);
		INFO("ForceRelease is expected to report the slot that is not allocated");
		CHECK(EnsureScope.GetCount() == 1);
		INFO("The free list is expected to be unchanged by the skipped release");
		CHECK(Storage.ComputeFreeSize() == FreeSizeBefore);
	}
	{
		// a free list holding the index twice hands it out twice
		const FMassEntityHandle First = Storage.AcquireOne();
		const FMassEntityHandle Second = Storage.AcquireOne();
		INFO("The skipped release is expected to leave the free list without a duplicate index");
		CHECK(First.Index != Second.Index);
	}
}

TEST_CASE_METHOD(FConcurrentStorageContractFixture, "Mass::Storage::Concurrent::ForceReleaseBatchSkipsUnallocatedSlots"
	, "[Mass][Storage][Concurrent][Debug]")
{
	UE::Mass::IEntityStorageInterface& Storage = GetStorage();

	const FMassEntityHandle LiveA = Storage.AcquireOne();
	const FMassEntityHandle Released = Storage.AcquireOne();
	const FMassEntityHandle LiveB = Storage.AcquireOne();
	CHECK(Storage.ReleaseOne(Released) == 1);
	const int32 ReleasedSerialNumber = Storage.GetSerialNumber(Released.Index);

	{
		// skips sit between and after released handles, so the free list loop has to skip the same positions
		const FMassEntityHandle Batch[] = { LiveA, Released, LiveB, LiveA };
		FReArmedEnsureScope EnsureScope(EnsureMessageContains(TEXT("ForceRelease callers guarantee every handle names an allocated slot")));
		const int32 FreeSizeBefore = Storage.ComputeFreeSize();
		INFO("Only the two allocated slots are expected to be released");
		CHECK(Storage.ForceRelease(Batch) == 2);
		// an ensure fires once per site until re-armed, so the second skip of the batch adds no report
		INFO("The first skipped slot is expected to be reported");
		CHECK(EnsureScope.GetCount() == 1);
		INFO("The free list is expected to grow by the two released slots only");
		CHECK(Storage.ComputeFreeSize() == FreeSizeBefore + 2);
		INFO("A skipped slot is expected to keep its generation and stay free");
		CHECK(Storage.GetSerialNumber(Released.Index) == ReleasedSerialNumber);
		CHECK(Storage.GetEntityState(Released.Index) == UE::Mass::IEntityStorageInterface::EEntityState::Free);
	}
}

TEST_CASE_METHOD(FConcurrentStorageContractFixture, "Mass::Storage::Concurrent::StaleHandlesRaiseNoDiagnostic", "[Mass][Storage][Concurrent][Debug]")
{
	constexpr int32 NumCycles = 2000;
	// more than one page, so the slots recycled span a page boundary
	constexpr int32 BatchSize = MaxEntitiesPerPage * 3 / 2;
	constexpr int32 MaxRecentRetired = BatchSize * 8;

	UE::Mass::IEntityStorageInterface& Storage = GetStorage();

	// the handles of the first cycle, the furthest behind their slots' generations
	TArray<FMassEntityHandle> OldestRetired;
	TArray<FMassEntityHandle> RecentRetired;
	TArray<FMassEntityHandle> Live;
	int32 NumLiveRejected = 0;
	int32 NumRetiredAccepted = 0;
	int32 NumRetiredReleased = 0;

	FReArmedEnsureScope EnsureScope(EnsureMessageContains(UnallocatedMatchEnsureText));
	for (int32 CycleIndex = 0; CycleIndex < NumCycles; ++CycleIndex)
	{
		Live.Reset();
		CHECK(Storage.Acquire(BatchSize, Live) == BatchSize);
		for (const FMassEntityHandle& LiveHandle : Live)
		{
			NumLiveRejected += Storage.IsValidHandle(LiveHandle) ? 0 : 1;
		}

		// queried and released both while their slots are allocated, here, and while they are free, after the release below
		for (int32 PassIndex = 0; PassIndex < 2; ++PassIndex)
		{
			for (const TArray<FMassEntityHandle>* RetiredHandles : { &OldestRetired, &RecentRetired })
			{
				for (const FMassEntityHandle& RetiredHandle : *RetiredHandles)
				{
					NumRetiredAccepted += Storage.IsValidHandle(RetiredHandle) ? 1 : 0;
					NumRetiredReleased += Storage.ReleaseOne(RetiredHandle);
				}
			}

			if (PassIndex == 0)
			{
				const int32 NumReleased = (CycleIndex % 2) ? Storage.ForceRelease(Live) : Storage.Release(Live);
				CHECK(NumReleased == BatchSize);
				if (CycleIndex == 0)
				{
					OldestRetired = Live;
				}
				RecentRetired.Append(Live);
				RecentRetired.RemoveAt(0, FMath::Max(0, RecentRetired.Num() - MaxRecentRetired), EAllowShrinking::No);
			}
		}
	}

	INFO("Every handle is expected to be valid until it is released");
	CHECK(NumLiveRejected == 0);
	INFO("No released handle is expected to be reported valid");
	CHECK(NumRetiredAccepted == 0);
	INFO("No released handle is expected to be released again");
	CHECK(NumRetiredReleased == 0);
	INFO("Released handles are in contract and are expected to raise no diagnostic");
	CHECK(EnsureScope.GetCount() == 0);
}
#endif // DO_ENSURE
#endif // WITH_MASSENTITY_DEBUG

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_MASS_CONCURRENT_RESERVE
