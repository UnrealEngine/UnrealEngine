// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "MassArchetypeData.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityUtils.h"
#include "HAL/IConsoleManager.h"
#include "Mass/Debugger.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

// Every test sets the override on its own manager first, so the console variables only apply where a test clears it
namespace UE::Mass::LLT::ArchetypeMemoryReclaimTest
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
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::FeatureOff", "[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		EntityManager->SetArchetypeMemoryReclaimOverride(false, 0);

		FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk());
		INFO("Setup: the archetype drained");
		REQUIRE(ArchetypeData.GetDrainCount() == 1);
		INFO("Nothing is reclaimed");
		CHECK(ArchetypeData.GetReclaimCount() == 0);
		INFO("Nothing is retained");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == 0);
	}

	// A drain whose slack exceeds the budget is reclaimed directly, leaving smaller retained archetypes in place.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::OverBudgetArrivalReclaimedDirectly",
		"[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& ZeroBudgetData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsIntsArchetype);
		FMassArchetypeData& SmallData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		FMassArchetypeData& LargeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype);

		EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
		FillAndDrain(*EntityManager, FloatsIntsArchetype, ZeroBudgetData.GetNumEntitiesPerChunk());
		INFO("A zero budget reclaims on drain");
		CHECK(ZeroBudgetData.GetReclaimCount() == 1);
		INFO("A zero budget retains nothing");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == 0);

		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
		FillAndDrain(*EntityManager, FloatsArchetype, SmallData.GetNumEntitiesPerChunk());
		const int64 SmallSlack = EntityManager->GetRetainedArchetypeSlack();
		INFO("Setup: the small archetype is retained");
		REQUIRE(SmallSlack > 0);

		EntityManager->SetArchetypeMemoryReclaimOverride(true, SmallSlack);
		FillAndDrain(*EntityManager, IntsArchetype, LargeData.GetNumEntitiesPerChunk() * 8);
		INFO("The arrival larger than the budget is reclaimed");
		CHECK(LargeData.GetReclaimCount() == 1);
		INFO("The retained archetype survives");
		CHECK(SmallData.GetReclaimCount() == 0);
		INFO("Only the retained archetype is counted");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == SmallSlack);
	}

	// A drain within the budget keeps its capacity and counts toward the retained total.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::UnderBudgetRetained", "[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());

		FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk());
		INFO("Nothing is reclaimed");
		CHECK(ArchetypeData.GetReclaimCount() == 0);
		INFO("The drained archetype is retained");
		CHECK(EntityManager->GetRetainedArchetypeSlack() > 0);
	}

	// A drain that takes the total over the budget reclaims the oldest drained archetype first.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::OverBudgetReclaimsOldest", "[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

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
		INFO("Setup: every archetype has slack");
		REQUIRE((FirstSlack > 0 && SecondSlack > 0 && ThirdSlack > 0));

		TArray<FMassEntityHandle> FirstEntities;
		TArray<FMassEntityHandle> SecondEntities;
		TArray<FMassEntityHandle> ThirdEntities;
		EntityManager->BatchCreateEntities(FloatsArchetype, FirstCount, FirstEntities);
		EntityManager->BatchCreateEntities(IntsArchetype, SecondCount, SecondEntities);
		EntityManager->BatchCreateEntities(FloatsIntsArchetype, ThirdCount, ThirdEntities);
		INFO("Setup: refilled archetypes leave the list");
		REQUIRE(EntityManager->GetRetainedArchetypeSlack() == 0);

		EntityManager->SetArchetypeMemoryReclaimOverride(true, FirstSlack + SecondSlack + ThirdSlack - 1);
		EntityManager->BatchDestroyEntities(FirstEntities);
		EntityManager->BatchDestroyEntities(SecondEntities);
		EntityManager->BatchDestroyEntities(ThirdEntities);
		INFO("The oldest drained archetype is reclaimed");
		CHECK(FirstData.GetReclaimCount() == 1);
		INFO("The second drained archetype is retained");
		CHECK(SecondData.GetReclaimCount() == 0);
		INFO("The newest drained archetype is retained");
		CHECK(ThirdData.GetReclaimCount() == 0);
		INFO("The total ends within the budget");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == SecondSlack + ThirdSlack);
	}

	// Refilling takes an archetype off the list, and the first add after a reclaim reserves for the whole peak at once.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::RefillLeavesListAndReservesPeak",
		"[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		const int32 PeakCount = ArchetypeData.GetNumEntitiesPerChunk() * 3;
		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());

		FillAndDrain(*EntityManager, FloatsArchetype, PeakCount);
		INFO("Setup: the drained archetype is retained");
		REQUIRE(EntityManager->GetRetainedArchetypeSlack() > 0);

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		INFO("Refilling takes the archetype and its bytes off the list");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == 0);
		EntityManager->DestroyEntity(Entity);

		EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
		INFO("Setup: the archetype is reclaimed");
		REQUIRE(ArchetypeData.GetReclaimCount() == 1);

		// Without the reservation, a single entity would leave far less slack than a refill to the peak
		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
		FillAndDrain(*EntityManager, FloatsArchetype, 1);
		const int64 SingleEntitySlack = EntityManager->GetRetainedArchetypeSlack();
		FillAndDrain(*EntityManager, FloatsArchetype, PeakCount);
		INFO("Refilling to the peak grows nothing past the first reservation");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == SingleEntitySlack);
	}

	// Lowering the budget reclaims the oldest drained archetypes at once rather than at the next drain.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::LoweringBudgetReclaims", "[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& OlderData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		FMassArchetypeData& NewerData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype);
		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());

		FillAndDrain(*EntityManager, FloatsArchetype, OlderData.GetNumEntitiesPerChunk());
		const int64 OlderSlack = EntityManager->GetRetainedArchetypeSlack();
		FillAndDrain(*EntityManager, IntsArchetype, NewerData.GetNumEntitiesPerChunk());
		const int64 NewerSlack = EntityManager->GetRetainedArchetypeSlack() - OlderSlack;
		INFO("Setup: both archetypes are retained");
		REQUIRE((OlderSlack > 0 && NewerSlack > 0));

		EntityManager->SetArchetypeMemoryReclaimOverride(true, NewerSlack);
		INFO("The older archetype is reclaimed");
		CHECK(OlderData.GetReclaimCount() == 1);
		INFO("The newer archetype is retained");
		CHECK(NewerData.GetReclaimCount() == 0);
		INFO("The total ends within the budget");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == NewerSlack);
	}

	// Enabling the feature takes in archetypes that drained while it was off.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::EnablingPicksUpEarlierDrains", "[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		EntityManager->SetArchetypeMemoryReclaimOverride(false, 0);

		FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk());
		INFO("Setup: nothing is retained while off");
		REQUIRE(EntityManager->GetRetainedArchetypeSlack() == 0);

		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
		INFO("Nothing is reclaimed");
		CHECK(ArchetypeData.GetReclaimCount() == 0);
		INFO("The earlier drain is retained");
		CHECK(EntityManager->GetRetainedArchetypeSlack() > 0);
	}

	// A batch move drains its source and refills a reclaimed target, and every entity keeps its archetype and fragment values.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::BatchMoveRoundTripKeepsEntities",
		"[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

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
		INFO("Setup: the source drained and was reclaimed");
		REQUIRE(SourceData.GetReclaimCount() == 1);
		INFO("Setup: every entity moved");
		REQUIRE(TaggedData.GetNumEntities() == Count);

		Collections.Reset();
		UE::Mass::Utils::CreateEntityCollections(*EntityManager, Entities, FMassArchetypeEntityCollection::NoDuplicates, Collections);
		EntityManager->BatchChangeTagsForEntities(Collections, FMassTagBitSet(), FMassTagBitSet(FTestTag_A::StaticStruct()));
		INFO("Setup: the tagged archetype drained and was reclaimed");
		REQUIRE(TaggedData.GetReclaimCount() == 1);
		INFO("The reclaimed source holds every entity again");
		CHECK(SourceData.GetNumEntities() == Count);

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
		INFO("Every entity keeps its archetype and fragment value");
		CHECK(bAllIntact);
	}

	// A single entity move drains its source and refills a reclaimed target, and the entity keeps its archetype and fragment value.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::SingleMoveRoundTripKeepsEntity",
		"[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& SourceData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value = 42.f;

		EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
		EntityManager->AddTagToEntity(Entity, FTestTag_A::StaticStruct());
		const FMassArchetypeHandle TaggedArchetype = EntityManager->GetArchetypeForEntity(Entity);
		FMassArchetypeData& TaggedData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(TaggedArchetype);
		INFO("Setup: the source drained and was reclaimed");
		REQUIRE(SourceData.GetReclaimCount() == 1);

		EntityManager->RemoveTagFromEntity(Entity, FTestTag_A::StaticStruct());
		INFO("Setup: the tagged archetype drained and was reclaimed");
		REQUIRE(TaggedData.GetReclaimCount() == 1);
		INFO("The entity is back in the reclaimed source");
		CHECK(EntityManager->GetArchetypeForEntity(Entity) == FloatsArchetype);
		INFO("The entity keeps its fragment value");
		CHECK(EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value == 42.f);
	}

#if !NO_CVARS
	// Clearing the override hands the manager to the console variables and applies them at once.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::ClearOverrideAppliesConsoleVariables",
		"[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
		FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk());
		const int64 RetainedSlack = EntityManager->GetRetainedArchetypeSlack();
		INFO("Setup: the drained archetype is retained");
		REQUIRE(RetainedSlack > 0);

		const FScopedArchetypeMemoryReclaimConsoleVariables ScopedConsoleVariables(TEXT("1"), TEXT("0"));
		INFO("The override shields the manager from the console variables");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == RetainedSlack);

		EntityManager->ClearArchetypeMemoryReclaimOverride();
		INFO("Clearing applies the zero budget");
		CHECK(ArchetypeData.GetReclaimCount() == 1);
		INFO("Nothing is retained");
		CHECK(EntityManager->GetRetainedArchetypeSlack() == 0);
	}
#endif // !NO_CVARS

	// The manual reclaim releases every drained archetype regardless of the manager's settings, and reports what it released.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::ManualReclaimIgnoresSettings", "[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& FloatsData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		FMassArchetypeData& IntsData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(IntsArchetype);
		EntityManager->SetArchetypeMemoryReclaimOverride(false, 0);

		FillAndDrain(*EntityManager, FloatsArchetype, FloatsData.GetNumEntitiesPerChunk());
		FillAndDrain(*EntityManager, IntsArchetype, IntsData.GetNumEntitiesPerChunk());
		INFO("Setup: nothing is reclaimed while off");
		REQUIRE(FloatsData.GetReclaimCount() + IntsData.GetReclaimCount() == 0);

		const FMassEntityManager::FArchetypeReclaimResult Result = EntityManager->ReclaimDrainedArchetypeSlack();
		INFO("The first archetype is reclaimed");
		CHECK(FloatsData.GetReclaimCount() == 1);
		INFO("The second archetype is reclaimed");
		CHECK(IntsData.GetReclaimCount() == 1);
		INFO("Both archetypes are counted");
		CHECK(Result.ArchetypeCount >= 2);
		INFO("The released bytes are reported");
		CHECK(Result.ReleasedBytes > 0);
	}

	// Turning the feature off gives reclaimed archetypes their capacity back.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::DisablingRestoresSlack", "[Mass][ArchetypeMemoryReclaim]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);

		FillAndDrain(*EntityManager, FloatsArchetype, ArchetypeData.GetNumEntitiesPerChunk() * 3);
		INFO("Setup: the archetype is reclaimed");
		REQUIRE(ArchetypeData.GetReclaimCount() == 1);

		// A reclaimed archetype has no slack to retain, so re-enabling only retains what the restore gave back
		EntityManager->SetArchetypeMemoryReclaimOverride(false, 0);
		EntityManager->SetArchetypeMemoryReclaimOverride(true, TNumericLimits<int64>::Max());
		INFO("The capacity is restored");
		CHECK(EntityManager->GetRetainedArchetypeSlack() > 0);
	}

#if WITH_MASSENTITY_DEBUG

	// A reclaim drops the per-hash space hints along with the chunks they pointed into.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::SpaceHintsCleared", "[Mass][ArchetypeMemoryReclaim][Debug]")
	{
		REQUIRE(EntityManager);

		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
		SharedValues.Sort();

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype, SharedValues);
		const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(Entity);
		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
		INFO("Setup: the shared values have a hint");
		REQUIRE(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValues) == 0);

		EntityManager->SetArchetypeMemoryReclaimOverride(true, 0);
		EntityManager->DestroyEntity(Entity);
		INFO("Setup: the archetype is reclaimed");
		REQUIRE(ArchetypeData.GetReclaimCount() == 1);
		INFO("The hint is gone");
		CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValues) == INDEX_NONE);
	}

	// The debugger lists a manager while it is initialized and drops it once it deinitializes.
	TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeMemoryReclaim::ActiveManagersFollowInitialization",
		"[Mass][ArchetypeMemoryReclaim][Debug]")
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
		INFO("An initialized manager is listed");
		CHECK(IsListed());

		LocalManager->Deinitialize();
		INFO("A deinitialized manager is not listed");
		CHECK_FALSE(IsListed());
	}

#endif // WITH_MASSENTITY_DEBUG

} // namespace UE::Mass::LLT::ArchetypeMemoryReclaimTest
