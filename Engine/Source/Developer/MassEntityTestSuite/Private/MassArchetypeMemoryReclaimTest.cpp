// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityUtils.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "MassEntityTestTypes.h"
#include "MassArchetypeData.h"
#include "Mass/ArchetypeTypes.h"
#include "HAL/IConsoleManager.h"
#include "Mass/Debugger.h"

#define LOCTEXT_NAMESPACE "MassTest"

// Every test sets the override on its own manager first, so the console variables only apply where a test clears it
namespace FMassArchetypeMemoryReclaimTest
{
	void FillAndDrain(FMassEntityManager& EntityManager, const FMassArchetypeHandle& Archetype, const int32 Count)
	{
		TArray<FMassEntityHandle> Entities;
		EntityManager.BatchCreateEntities(Archetype, Count, Entities);
		EntityManager.BatchDestroyEntities(Entities);
	}

#if !NO_CVARS
	/**
	 * Sets the mass.ArchetypeMemoryReclaim console variables for its lifetime and restores the original values afterwards.
	 * Writes at each variable's current priority, since a lower one would be ignored.
	 */
	struct FScopedArchetypeMemoryReclaimConsoleVariables
	{
		FScopedArchetypeMemoryReclaimConsoleVariables(const TCHAR* Enabled, const TCHAR* BudgetMiB)
			: EnabledVariable(*IConsoleManager::Get().FindConsoleVariable(TEXT("mass.ArchetypeMemoryReclaim.Enabled")))
			, BudgetVariable(*IConsoleManager::Get().FindConsoleVariable(TEXT("mass.ArchetypeMemoryReclaim.BudgetMiB")))
			, OriginalEnabled(EnabledVariable.GetString())
			, OriginalBudgetMiB(BudgetVariable.GetString())
		{
			EnabledVariable.Set(Enabled, static_cast<EConsoleVariableFlags>(EnabledVariable.GetFlags() & ECVF_SetByMask));
			BudgetVariable.Set(BudgetMiB, static_cast<EConsoleVariableFlags>(BudgetVariable.GetFlags() & ECVF_SetByMask));
		}

		~FScopedArchetypeMemoryReclaimConsoleVariables()
		{
			EnabledVariable.Set(*OriginalEnabled, static_cast<EConsoleVariableFlags>(EnabledVariable.GetFlags() & ECVF_SetByMask));
			BudgetVariable.Set(*OriginalBudgetMiB, static_cast<EConsoleVariableFlags>(BudgetVariable.GetFlags() & ECVF_SetByMask));
		}

		UE_NONCOPYABLE(FScopedArchetypeMemoryReclaimConsoleVariables);

	private:
		IConsoleVariable& EnabledVariable;
		IConsoleVariable& BudgetVariable;
		FString OriginalEnabled;
		FString OriginalBudgetMiB;
	};
#endif // !NO_CVARS

	// With the feature off a drained archetype keeps its capacity and nothing is retained.
	struct FArchetypeMemoryReclaim_FeatureOff : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			EntityManager->SetArchetypeMemoryReclaimOverride(false, 0);

			FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk());
			AITEST_EQUAL("Setup: the archetype drained", ArchetypeData.GetDrainCount(), 1);
			AITEST_EQUAL("Nothing is reclaimed", ArchetypeData.GetReclaimCount(), 0);
			AITEST_EQUAL("Nothing is retained", EntityManager->GetRetainedArchetypeSlack(), 0ll);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_FeatureOff, "System.Mass.ArchetypeMemoryReclaim.FeatureOff");

	// A drain whose slack exceeds the budget is reclaimed directly, leaving smaller retained archetypes in place.
	struct FArchetypeMemoryReclaim_OverBudgetArrivalReclaimedDirectly : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& ZeroBudgetData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsIntsArchetype);
			FMassArchetypeData& SmallData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			FMassArchetypeData& LargeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype);

			EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
			FillAndDrain(*EntityManager, FloatsIntsArchetype, ZeroBudgetData.GetNumEntitiesPerChunk());
			AITEST_EQUAL("A zero budget reclaims on drain", ZeroBudgetData.GetReclaimCount(), 1);
			AITEST_EQUAL("A zero budget retains nothing", EntityManager->GetRetainedArchetypeSlack(), 0ll);

			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
			FillAndDrain(*EntityManager, FloatsArchetype, SmallData.GetNumEntitiesPerChunk());
			const int64 SmallSlack = EntityManager->GetRetainedArchetypeSlack();
			AITEST_TRUE("Setup: the small archetype is retained", SmallSlack > 0);

			EntityManager->SetArchetypeMemoryReclaimOverride(true, SmallSlack);
			FillAndDrain(*EntityManager, IntsArchetype, LargeData.GetNumEntitiesPerChunk() * 8);
			AITEST_EQUAL("The arrival larger than the budget is reclaimed", LargeData.GetReclaimCount(), 1);
			AITEST_EQUAL("The retained archetype survives", SmallData.GetReclaimCount(), 0);
			AITEST_EQUAL("Only the retained archetype is counted", EntityManager->GetRetainedArchetypeSlack(), SmallSlack);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_OverBudgetArrivalReclaimedDirectly,
		"System.Mass.ArchetypeMemoryReclaim.OverBudgetArrivalReclaimedDirectly");

	// A drain within the budget keeps its capacity and counts toward the retained total.
	struct FArchetypeMemoryReclaim_UnderBudgetRetained : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());

			FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk());
			AITEST_EQUAL("Nothing is reclaimed", ArchetypeData.GetReclaimCount(), 0);
			AITEST_TRUE("The drained archetype is retained", EntityManager->GetRetainedArchetypeSlack() > 0);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_UnderBudgetRetained, "System.Mass.ArchetypeMemoryReclaim.UnderBudgetRetained");

	// A drain that takes the total over the budget reclaims the oldest drained archetype first.
	struct FArchetypeMemoryReclaim_OverBudgetReclaimsOldest : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& FirstData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			FMassArchetypeData& SecondData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype);
			FMassArchetypeData& ThirdData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsIntsArchetype);
			const int32 FirstCount = FirstData.GetNumEntitiesPerChunk();
			const int32 SecondCount = SecondData.GetNumEntitiesPerChunk();
			const int32 ThirdCount = ThirdData.GetNumEntitiesPerChunk();

			// Draining the same counts again later leaves the same slack, so measure each archetype's slack up front
			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
			FillAndDrain(*EntityManager, FloatsArchetype, FirstCount);
			const int64 FirstSlack = EntityManager->GetRetainedArchetypeSlack();
			FillAndDrain(*EntityManager, IntsArchetype, SecondCount);
			const int64 SecondSlack = EntityManager->GetRetainedArchetypeSlack() - FirstSlack;
			FillAndDrain(*EntityManager, FloatsIntsArchetype, ThirdCount);
			const int64 ThirdSlack = EntityManager->GetRetainedArchetypeSlack() - FirstSlack - SecondSlack;
			AITEST_TRUE("Setup: every archetype has slack", FirstSlack > 0 && SecondSlack > 0 && ThirdSlack > 0);

			TArray<FMassEntityHandle> FirstEntities;
			TArray<FMassEntityHandle> SecondEntities;
			TArray<FMassEntityHandle> ThirdEntities;
			EntityManager->BatchCreateEntities(FloatsArchetype, FirstCount, FirstEntities);
			EntityManager->BatchCreateEntities(IntsArchetype, SecondCount, SecondEntities);
			EntityManager->BatchCreateEntities(FloatsIntsArchetype, ThirdCount, ThirdEntities);
			AITEST_EQUAL("Setup: refilled archetypes leave the list", EntityManager->GetRetainedArchetypeSlack(), 0ll);

			EntityManager->SetArchetypeMemoryReclaimOverride(true, FirstSlack + SecondSlack + ThirdSlack - 1);
			EntityManager->BatchDestroyEntities(FirstEntities);
			EntityManager->BatchDestroyEntities(SecondEntities);
			EntityManager->BatchDestroyEntities(ThirdEntities);
			AITEST_EQUAL("The oldest drained archetype is reclaimed", FirstData.GetReclaimCount(), 1);
			AITEST_EQUAL("The second drained archetype is retained", SecondData.GetReclaimCount(), 0);
			AITEST_EQUAL("The newest drained archetype is retained", ThirdData.GetReclaimCount(), 0);
			AITEST_EQUAL("The total ends within the budget", EntityManager->GetRetainedArchetypeSlack(), SecondSlack + ThirdSlack);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_OverBudgetReclaimsOldest,
		"System.Mass.ArchetypeMemoryReclaim.OverBudgetReclaimsOldest");

	// Refilling takes an archetype off the list, and the first add after a reclaim reserves for the whole peak at once.
	struct FArchetypeMemoryReclaim_RefillLeavesListAndReservesPeak : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			const int32 PeakCount = ArchetypeData.GetNumEntitiesPerChunk() * 3;
			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());

			FillAndDrain(*EntityManager, FloatsArchetype, PeakCount);
			AITEST_TRUE("Setup: the drained archetype is retained", EntityManager->GetRetainedArchetypeSlack() > 0);

			const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
			AITEST_EQUAL("Refilling takes the archetype and its bytes off the list", EntityManager->GetRetainedArchetypeSlack(), 0ll);
			EntityManager->DestroyEntity(Entity);

			EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
			AITEST_EQUAL("Setup: the archetype is reclaimed", ArchetypeData.GetReclaimCount(), 1);

			// Without the reservation, a single entity would leave far less slack than a refill to the peak
			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
			FillAndDrain(*EntityManager, FloatsArchetype, 1);
			const int64 SingleEntitySlack = EntityManager->GetRetainedArchetypeSlack();
			FillAndDrain(*EntityManager, FloatsArchetype, PeakCount);
			AITEST_EQUAL("Refilling to the peak grows nothing past the first reservation",
				EntityManager->GetRetainedArchetypeSlack(), SingleEntitySlack);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_RefillLeavesListAndReservesPeak,
		"System.Mass.ArchetypeMemoryReclaim.RefillLeavesListAndReservesPeak");

	// Lowering the budget reclaims the oldest drained archetypes at once rather than at the next drain.
	struct FArchetypeMemoryReclaim_LoweringBudgetReclaims : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& OlderData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			FMassArchetypeData& NewerData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype);
			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());

			FillAndDrain(*EntityManager, FloatsArchetype, OlderData.GetNumEntitiesPerChunk());
			const int64 OlderSlack = EntityManager->GetRetainedArchetypeSlack();
			FillAndDrain(*EntityManager, IntsArchetype, NewerData.GetNumEntitiesPerChunk());
			const int64 NewerSlack = EntityManager->GetRetainedArchetypeSlack() - OlderSlack;
			AITEST_TRUE("Setup: both archetypes are retained", OlderSlack > 0 && NewerSlack > 0);

			EntityManager->SetArchetypeMemoryReclaimOverride(true, NewerSlack);
			AITEST_EQUAL("The older archetype is reclaimed", OlderData.GetReclaimCount(), 1);
			AITEST_EQUAL("The newer archetype is retained", NewerData.GetReclaimCount(), 0);
			AITEST_EQUAL("The total ends within the budget", EntityManager->GetRetainedArchetypeSlack(), NewerSlack);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_LoweringBudgetReclaims, "System.Mass.ArchetypeMemoryReclaim.LoweringBudgetReclaims");

	// Enabling the feature takes in archetypes that drained while it was off.
	struct FArchetypeMemoryReclaim_EnablingPicksUpEarlierDrains : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			EntityManager->SetArchetypeMemoryReclaimOverride(false, 0);

			FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk());
			AITEST_EQUAL("Setup: nothing is retained while off", EntityManager->GetRetainedArchetypeSlack(), 0ll);

			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
			AITEST_EQUAL("Nothing is reclaimed", ArchetypeData.GetReclaimCount(), 0);
			AITEST_TRUE("The earlier drain is retained", EntityManager->GetRetainedArchetypeSlack() > 0);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_EnablingPicksUpEarlierDrains,
		"System.Mass.ArchetypeMemoryReclaim.EnablingPicksUpEarlierDrains");

	// A batch move drains its source and refills a reclaimed target, and every entity keeps its archetype and fragment values.
	struct FArchetypeMemoryReclaim_BatchMoveRoundTripKeepsEntities : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& SourceData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			const int32 Count = SourceData.GetNumEntitiesPerChunk() * 3;

			TArray<FMassEntityHandle> Entities;
			EntityManager->BatchCreateEntities(FloatsArchetype, Count, Entities);
			float Value = 0.f;
			for (const FMassEntityHandle& Entity : Entities)
			{
				EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value = Value;
				Value += 1.f;
			}

			EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
			TArray<FMassArchetypeEntityCollection> Collections;
			UE::Mass::Utils::CreateEntityCollections(*EntityManager, Entities, FMassArchetypeEntityCollection::NoDuplicates, Collections);
			EntityManager->BatchChangeTagsForEntities(Collections, FMassTagBitSet(FTestTag_A::StaticStruct()), FMassTagBitSet());
			const FMassArchetypeHandle TaggedArchetype = EntityManager->GetArchetypeForEntity(Entities[0]);
			FMassArchetypeData& TaggedData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(TaggedArchetype);
			AITEST_EQUAL("Setup: the source drained and was reclaimed", SourceData.GetReclaimCount(), 1);
			AITEST_EQUAL("Setup: every entity moved", TaggedData.GetNumEntities(), Count);

			Collections.Reset();
			UE::Mass::Utils::CreateEntityCollections(*EntityManager, Entities, FMassArchetypeEntityCollection::NoDuplicates, Collections);
			EntityManager->BatchChangeTagsForEntities(Collections, FMassTagBitSet(), FMassTagBitSet(FTestTag_A::StaticStruct()));
			AITEST_EQUAL("Setup: the tagged archetype drained and was reclaimed", TaggedData.GetReclaimCount(), 1);
			AITEST_EQUAL("The reclaimed source holds every entity again", SourceData.GetNumEntities(), Count);

			bool bAllIntact = true;
			float ExpectedValue = 0.f;
			for (const FMassEntityHandle& Entity : Entities)
			{
				bAllIntact = bAllIntact
					&& EntityManager->IsEntityActive(Entity)
					&& EntityManager->GetArchetypeForEntity(Entity) == FloatsArchetype
					&& EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value == ExpectedValue;
				ExpectedValue += 1.f;
			}
			AITEST_TRUE("Every entity keeps its archetype and fragment value", bAllIntact);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_BatchMoveRoundTripKeepsEntities,
		"System.Mass.ArchetypeMemoryReclaim.BatchMoveRoundTripKeepsEntities");

	// A single entity move drains its source and refills a reclaimed target, and the entity keeps its archetype and fragment value.
	struct FArchetypeMemoryReclaim_SingleMoveRoundTripKeepsEntity : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& SourceData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
			EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value = 42.f;

			EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
			EntityManager->AddTagToEntity(Entity, FTestTag_A::StaticStruct());
			const FMassArchetypeHandle TaggedArchetype = EntityManager->GetArchetypeForEntity(Entity);
			FMassArchetypeData& TaggedData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(TaggedArchetype);
			AITEST_EQUAL("Setup: the source drained and was reclaimed", SourceData.GetReclaimCount(), 1);

			EntityManager->RemoveTagFromEntity(Entity, FTestTag_A::StaticStruct());
			AITEST_EQUAL("Setup: the tagged archetype drained and was reclaimed", TaggedData.GetReclaimCount(), 1);
			AITEST_TRUE("The entity is back in the reclaimed source", EntityManager->GetArchetypeForEntity(Entity) == FloatsArchetype);
			const float StoredValue = EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value;
			AITEST_EQUAL("The entity keeps its fragment value", StoredValue, 42.f);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_SingleMoveRoundTripKeepsEntity,
		"System.Mass.ArchetypeMemoryReclaim.SingleMoveRoundTripKeepsEntity");

#if !NO_CVARS
	// Clearing the override hands the manager to the console variables and applies them at once.
	struct FArchetypeMemoryReclaim_ClearOverrideAppliesConsoleVariables : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
			FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk());
			const int64 RetainedSlack = EntityManager->GetRetainedArchetypeSlack();
			AITEST_TRUE("Setup: the drained archetype is retained", RetainedSlack > 0);

			const FScopedArchetypeMemoryReclaimConsoleVariables ScopedConsoleVariables(TEXT("1"), TEXT("0"));
			AITEST_EQUAL("The override shields the manager from the console variables", EntityManager->GetRetainedArchetypeSlack(), RetainedSlack);

			EntityManager->ClearArchetypeMemoryReclaimOverride();
			AITEST_EQUAL("Clearing applies the zero budget", ArchetypeData.GetReclaimCount(), 1);
			AITEST_EQUAL("Nothing is retained", EntityManager->GetRetainedArchetypeSlack(), 0ll);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_ClearOverrideAppliesConsoleVariables,
		"System.Mass.ArchetypeMemoryReclaim.ClearOverrideAppliesConsoleVariables");
#endif // !NO_CVARS

	// The manual reclaim releases every drained archetype regardless of the manager's settings, and reports what it released.
	struct FArchetypeMemoryReclaim_ManualReclaimIgnoresSettings : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& FloatsData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			FMassArchetypeData& IntsData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype);
			EntityManager->SetArchetypeMemoryReclaimOverride(false, 0);

			FillAndDrain(*EntityManager, FloatsArchetype, FloatsData.GetNumEntitiesPerChunk());
			FillAndDrain(*EntityManager, IntsArchetype, IntsData.GetNumEntitiesPerChunk());
			AITEST_EQUAL("Setup: nothing is reclaimed while off", FloatsData.GetReclaimCount() + IntsData.GetReclaimCount(), 0);

			const FMassEntityManager::FArchetypeReclaimResult Result = EntityManager->ReclaimDrainedArchetypeSlack();
			AITEST_EQUAL("The first archetype is reclaimed", FloatsData.GetReclaimCount(), 1);
			AITEST_EQUAL("The second archetype is reclaimed", IntsData.GetReclaimCount(), 1);
			AITEST_TRUE("Both archetypes are counted", Result.ArchetypeCount >= 2);
			AITEST_TRUE("The released bytes are reported", Result.ReleasedBytes > 0);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_ManualReclaimIgnoresSettings,
		"System.Mass.ArchetypeMemoryReclaim.ManualReclaimIgnoresSettings");

	// Turning the feature off gives reclaimed archetypes their capacity back.
	struct FArchetypeMemoryReclaim_DisablingRestoresSlack : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
			EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);

			FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk() * 3);
			AITEST_EQUAL("Setup: the archetype is reclaimed", ArchetypeData.GetReclaimCount(), 1);

			// A reclaimed archetype has no slack to retain, so re-enabling only retains what the restore gave back
			EntityManager->SetArchetypeMemoryReclaimOverride(false, 0);
			EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
			AITEST_TRUE("The capacity is restored", EntityManager->GetRetainedArchetypeSlack() > 0);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_DisablingRestoresSlack, "System.Mass.ArchetypeMemoryReclaim.DisablingRestoresSlack");

#if WITH_MASSENTITY_DEBUG

	// A reclaim drops the per-hash space hints along with the chunks they pointed into.
	struct FArchetypeMemoryReclaim_SpaceHintsCleared : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FMassArchetypeSharedFragmentValues SharedValues;
			SharedValues.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
			SharedValues.Sort();

			const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype, SharedValues);
			const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(Entity);
			FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
			AITEST_EQUAL("Setup: the shared values have a hint", ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValues), 0);

			EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
			EntityManager->DestroyEntity(Entity);
			AITEST_EQUAL("Setup: the archetype is reclaimed", ArchetypeData.GetReclaimCount(), 1);
			AITEST_EQUAL("The hint is gone", ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValues), static_cast<int32>(INDEX_NONE));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_SpaceHintsCleared, "System.Mass.ArchetypeMemoryReclaim.SpaceHintsCleared");

	// The debugger lists a manager while it is initialized and drops it once it deinitializes.
	struct FArchetypeMemoryReclaim_ActiveManagersFollowInitialization : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			const TSharedRef<FMassEntityManager> LocalManager = MakeShareable(new FMassEntityManager());
			FMassEntityManagerStorageInitParams InitializationParams;
			InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
			LocalManager->Initialize(InitializationParams);

			const auto IsListed = [&LocalManager]()
			{
				return FMassDebugger::GetActiveEntityManagers().ContainsByPredicate([&LocalManager](const TSharedPtr<const FMassEntityManager>& Manager)
				{
					return Manager.Get() == &LocalManager.Get();
				});
			};
			AITEST_TRUE("An initialized manager is listed", IsListed());

			LocalManager->Deinitialize();
			AITEST_FALSE("A deinitialized manager is not listed", IsListed());

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FArchetypeMemoryReclaim_ActiveManagersFollowInitialization,
		"System.Mass.ArchetypeMemoryReclaim.ActiveManagersFollowInitialization");

#endif // WITH_MASSENTITY_DEBUG

} // namespace FMassArchetypeMemoryReclaimTest

#undef LOCTEXT_NAMESPACE
