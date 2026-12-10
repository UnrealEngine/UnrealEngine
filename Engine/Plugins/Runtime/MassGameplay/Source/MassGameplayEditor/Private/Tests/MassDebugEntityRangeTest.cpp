// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCommonTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_MASSGAMEPLAY_DEBUG

#include "Mass/Debugger.h"
#include "Mass/EntityManager.h"
#include "MassCommonFragments.h"
#include "MassGameplayDebugTypes.h"
#include "Misc/AutomationTest.h"

namespace UE::Mass::Debug::EntityRangeTest
{
	/** Upper bound on the output arrays' capacity. The ranges under test span up to INT_MAX indices, while the storage holds only a handful. */
	constexpr int32 MaxExpectedCapacity = 1024;

	void TestDebugEntityRanges(FAutomationTestBase& Test, const FString& StorageName, const FMassEntityManagerStorageInitParams& InitParams)
	{
		const TSharedRef<FMassEntityManager> EntityManager = MakeShareable(new FMassEntityManager());
		EntityManager->Initialize(InitParams);

		const FMassArchetypeHandle TransformArchetype = EntityManager->CreateArchetype({ FTransformFragment::StaticStruct() });
		const FMassArchetypeHandle NoTransformArchetype = EntityManager->CreateArchetype({ FAgentRadiusFragment::StaticStruct() });

		const FMassEntityHandle KeptEntityA = EntityManager->CreateEntity(TransformArchetype);
		const FMassEntityHandle DestroyedEntity = EntityManager->CreateEntity(TransformArchetype);
		EntityManager->CreateEntity(NoTransformArchetype);
		// last created, so in the single-threaded storage it sits at the clamp bound Num() - 1
		const FMassEntityHandle KeptEntityB = EntityManager->CreateEntity(TransformArchetype);
		EntityManager->GetFragmentDataChecked<FTransformFragment>(KeptEntityA).GetMutableTransform().SetLocation(FVector(100., 0., 0.));
		EntityManager->GetFragmentDataChecked<FTransformFragment>(KeptEntityB).GetMutableTransform().SetLocation(FVector(0., 200., 0.));
		// leaves a released slot inside the range
		EntityManager->DestroyEntity(DestroyedEntity);

		struct FRangeCase
		{
			const TCHAR* Name;
			int32 Begin;
			int32 End;
			bool bExpectsA;
			bool bExpectsB;
		};
		const FRangeCase Cases[] =
		{
			{ TEXT("(0, INT_MAX)"), 0, MAX_int32, true, true },
			{ TEXT("(-100, INT_MAX)"), -100, MAX_int32, true, true },
			{ TEXT("(0, first entity)"), 0, KeptEntityA.Index, true, false },
			{ TEXT("(last entity, INT_MAX)"), KeptEntityB.Index, MAX_int32, false, true },
			{ TEXT("(INT_MAX, INT_MAX)"), MAX_int32, MAX_int32, false, false },
			{ TEXT("reversed (INT_MAX, 0)"), MAX_int32, 0, false, false },
		};

		for (const FRangeCase& Case : Cases)
		{
			const FString What = FString::Printf(TEXT("%s storage, range %s:"), *StorageName, Case.Name);
			SetDebugEntityRange(Case.Begin, Case.End);

			TArray<FMassEntityHandle> Entities;
			TArray<FVector> Locations;
			GetDebugEntitiesAndLocations(*EntityManager, Entities, Locations);

			Test.TestTrue(What + TEXT(" output capacity is not sized by the range")
				, Entities.Max() <= MaxExpectedCapacity && Locations.Max() <= MaxExpectedCapacity);
			if (!Test.TestEqual(What + TEXT(" one location per entity"), Locations.Num(), Entities.Num()))
			{
				continue;
			}

			const int32 ExpectedEntityCount = (Case.bExpectsA ? 1 : 0) + (Case.bExpectsB ? 1 : 0);
			Test.TestEqual(What + TEXT(" only the live entities with a transform"), Entities.Num(), ExpectedEntityCount);
			const int32 IndexA = Entities.Find(KeptEntityA);
			const int32 IndexB = Entities.Find(KeptEntityB);
			if (Test.TestEqual(What + TEXT(" first entity found"), IndexA != INDEX_NONE, Case.bExpectsA) && Case.bExpectsA)
			{
				Test.TestEqual(What + TEXT(" location of the first entity"), Locations[IndexA], FVector(100., 0., 0.));
			}
			if (Test.TestEqual(What + TEXT(" last entity found"), IndexB != INDEX_NONE, Case.bExpectsB) && Case.bExpectsB)
			{
				Test.TestEqual(What + TEXT(" location of the last entity"), Locations[IndexB], FVector(0., 200., 0.));
			}
		}

		EntityManager->Deinitialize();
	}
} // namespace UE::Mass::Debug::EntityRangeTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassDebugEntityRangeTest, "System.Mass.Debug.EntityRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMassDebugEntityRangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Mass::Debug;

	int32 PreviousBegin = INDEX_NONE;
	int32 PreviousEnd = INDEX_NONE;
	GetDebugEntitiesRange(PreviousBegin, PreviousEnd);

	// both storages: they derive Num(), the bound the range is clamped to, differently
	FMassEntityManagerStorageInitParams SingleThreadedParams;
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SingleThreadedParams.Emplace<FMassEntityManager_InitParams_SingleThreaded>();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	EntityRangeTest::TestDebugEntityRanges(*this, TEXT("Single-threaded"), SingleThreadedParams);

#if WITH_MASS_CONCURRENT_RESERVE
	FMassEntityManagerStorageInitParams ConcurrentParams;
	// one 1024-slot page holds these entities; the small MaxEntityCount keeps the page table at 64 entries
	ConcurrentParams.Emplace<FMassEntityManager_InitParams_Concurrent>(FMassEntityManager_InitParams_Concurrent{
		.MaxEntityCount = 1 << 16
		, .MaxEntitiesPerPage = 1 << 10 });
	EntityRangeTest::TestDebugEntityRanges(*this, TEXT("Concurrent"), ConcurrentParams);
#endif // WITH_MASS_CONCURRENT_RESERVE

	SetDebugEntityRange(PreviousBegin, PreviousEnd);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_MASSGAMEPLAY_DEBUG
