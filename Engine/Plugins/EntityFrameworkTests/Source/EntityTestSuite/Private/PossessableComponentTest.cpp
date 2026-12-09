// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Agent/VerseAgent.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "PossessableComponent.h"
#include "PossessorComponent.h"
#include "VerseContentScope.h"
#include "VerseVM/VVMExecutionContext.h"

#define LOCTEXT_NAMESPACE "PossessableComponentTest"

#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

// BeginPossess is a <native_callable><decides> function, so it must be called inside an
// FDecidesContext::Transact to provide a failure context.
static TOptional<EVerseTrue> TestBeginPossess(verse::possessor_component* Possessor, verse::possessable_component* Possessable)
{
	return FDecidesContext::Transact([&](FDecidesContext DecidesContext)
		{
			TIfNoRuntimeError<TOptional<EVerseTrue>> Result = Possessor->BeginPossess(verse::FExecutionContext::GetActiveContext(), DecidesContext, Possessable);
			return Result ? *Result : TOptional<EVerseTrue>{};
		});
}

//----------------------------------------------------------------------//
// Test harness
//----------------------------------------------------------------------//
#define POSSESSABLE_TEST_HARNESS                                                                                \
	FEntityTestHelpers::FEntityTestContext TestContext;                                                         \
	UWorld* World = TestContext.TestWorld;                                                                      \
	check(World);                                                                                               \
	verse::FTransientContentScopeGuard ContentScopeGuard(World);                                                \
	verse::entity* Entity = NewObject<verse::entity>(World);                                                    \
	check(Entity);                                                                                              \
	verse::possessable_component* PossessableComponent = NewObject<verse::possessable_component>(Entity);       \
	Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessableComponent }));                     \
	FEntityAutomationAccess::NotifyInitialize(Entity, World);                                                   \
	FEntityAutomationAccess::NotifyAddedToScene(Entity, World);                                                 \
	FEntityAutomationAccess::NotifyBeginSimulation(Entity);                                                     \
	verse::agent* Agent1 = NewObject<verse::agent>(World);                                                      \
	verse::possessor_component* PossessorComponent1 = NewObject<verse::possessor_component>(Agent1);            \
	Agent1->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessorComponent1 }));                                \
	verse::agent* Agent2 = NewObject<verse::agent>(World);                                                      \
	verse::possessor_component* PossessorComponent2 = NewObject<verse::possessor_component>(Agent2);            \
	Agent2->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessorComponent2 }));                                \
	ON_SCOPE_EXIT                                                                                               \
	{                                                                                                           \
		FEntityAutomationAccess::Shutdown(Entity, World);                                                       \
	};

	BEGIN_DEFINE_SPEC(FPossessableComponentTestFixture, "SceneGraph.Entity.Possession.PossessableComponent", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FPossessableComponentTestFixture)

	void FPossessableComponentTestFixture::Define()
	{
		BeforeEach([]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
		});

		AfterEach([]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("InitialState", [this]()
		{
			It("AgentIsUnsetWhenNotPossessed", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				ENTITY_TEST_FALSE(TEXT("Agent should be unset on a fresh possessable_component"), PossessableComponent->GetPossessingAgent().IsSet());
			});
		});

		Describe("BeginPossess", [this]()
		{
			It("BindsAgentAfterSuccessfulPossess", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				ENTITY_TEST_TRUE(TEXT("BeginPossess should succeed on an unpossessed component"), TestBeginPossess(PossessorComponent1, PossessableComponent).IsSet());
				ENTITY_TEST_TRUE(TEXT("Agent should be set after BeginPossess"), PossessableComponent->GetPossessingAgent().IsSet());
				ENTITY_TEST_EQUAL(TEXT("Agent field should point to Agent1"), PossessableComponent->GetPossessingAgent().GetValue().Get(), Agent1);
			});

			It("FailsWhenEntityAlreadyPossessed", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				TestBeginPossess(PossessorComponent2, PossessableComponent);
				ENTITY_TEST_FALSE(TEXT("BeginPossess should fail when already possessed"), PossessableComponent->GetPossessingAgent().GetValue().Get() == Agent2);
				ENTITY_TEST_EQUAL(TEXT("Original possessor should be unchanged"), PossessableComponent->GetPossessingAgent().GetValue().Get(), Agent1);
			});

			It("AppearsInAgentPossessedEntities", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				ENTITY_TEST_TRUE(TEXT("PossessableComponent should appear in PossessorComponent1->PossessedEntities"), PossessorComponent1->GetPossessedEntities().Contains(PossessableComponent));
			});
		});

		Describe("EndPossess", [this]()
		{
			It("ClearsAgentAfterEndPossess", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				PossessorComponent1->EndPossess(verse::FExecutionContext::GetActiveContext(), PossessableComponent);
				ENTITY_TEST_FALSE(TEXT("Agent should be unset after EndPossess"), PossessableComponent->GetPossessingAgent().IsSet());
			});

			It("RemovesFromAgentPossessedEntities", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				PossessorComponent1->EndPossess(verse::FExecutionContext::GetActiveContext(), PossessableComponent);
				ENTITY_TEST_FALSE(TEXT("PossessableComponent should be removed from Agent1->PossessedEntities"), PossessorComponent1->GetPossessedEntities().Contains(PossessableComponent));
			});

			It("IsNoOpWhenNotPossessed", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				PossessorComponent1->EndPossess(verse::FExecutionContext::GetActiveContext(), PossessableComponent);
				ENTITY_TEST_FALSE(TEXT("Agent should remain unset after no-op EndPossess"), PossessableComponent->GetPossessingAgent().IsSet());
				ENTITY_TEST_EQUAL(TEXT("PossessedEntities should be empty"), PossessorComponent1->GetPossessedEntities().Num(), 0);
			});

			It("IsNoOpWhenCalledByNonPossessor", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				PossessorComponent2->EndPossess(verse::FExecutionContext::GetActiveContext(), PossessableComponent);
				ENTITY_TEST_TRUE(TEXT("PossessableComponent should still be possessed by Agent1"), PossessableComponent->GetPossessingAgent().IsSet());
				ENTITY_TEST_EQUAL(TEXT("Possessor should still be Agent1"), PossessableComponent->GetPossessingAgent().GetValue().Get(), Agent1);
			});
		});

		Describe("AgentToEntityCardinality", [this]()
		{
			It("AgentCanPossessMultipleEntitiesSimultaneously", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				verse::entity* Entity2 = NewObject<verse::entity>(World);
				verse::possessable_component* PossessableComponent2 = NewObject<verse::possessable_component>(Entity2);
				Entity2->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessableComponent2 }));
				FEntityAutomationAccess::NotifyInitialize(Entity2, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity2);

				verse::entity* Entity3 = NewObject<verse::entity>(World);
				verse::possessable_component* PossessableComponent3 = NewObject<verse::possessable_component>(Entity3);
				Entity3->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessableComponent3 }));
				FEntityAutomationAccess::NotifyInitialize(Entity3, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity3, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity3);

				TestBeginPossess(PossessorComponent1, PossessableComponent);
				TestBeginPossess(PossessorComponent1, PossessableComponent2);
				TestBeginPossess(PossessorComponent1, PossessableComponent3);
				ENTITY_TEST_EQUAL(TEXT("Agent1 should possess 3 entities"), PossessorComponent1->GetPossessedEntities().Num(), 3);

				FEntityAutomationAccess::Shutdown(Entity2, World);
				FEntityAutomationAccess::Shutdown(Entity3, World);
			});

			It("PossessedEntitiesCountDecreasesOnEndPossess", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				verse::entity* Entity2 = NewObject<verse::entity>(World);
				verse::possessable_component* PossessableComponent2 = NewObject<verse::possessable_component>(Entity2);
				Entity2->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessableComponent2 }));
				FEntityAutomationAccess::NotifyInitialize(Entity2, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity2);

				TestBeginPossess(PossessorComponent1, PossessableComponent);
				TestBeginPossess(PossessorComponent1, PossessableComponent2);
				ENTITY_TEST_EQUAL(TEXT("Should possess 2"), PossessorComponent1->GetPossessedEntities().Num(), 2);

				PossessorComponent1->EndPossess(verse::FExecutionContext::GetActiveContext(), PossessableComponent);
				ENTITY_TEST_EQUAL(TEXT("Should possess 1 after EndPossess"), PossessorComponent1->GetPossessedEntities().Num(), 1);
				ENTITY_TEST_TRUE(TEXT("Remaining should be PossessableComponent2"), PossessorComponent1->GetPossessedEntities().Contains(PossessableComponent2));

				FEntityAutomationAccess::Shutdown(Entity2, World);
			});
		});

		Describe("EntityToAgentCardinality", [this]()
		{
			It("EntityCanOnlyBePossessedByOneAgentAtATime", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				TestBeginPossess(PossessorComponent2, PossessableComponent);
				ENTITY_TEST_FALSE(TEXT("Second BeginPossess should fail"), PossessableComponent->GetPossessingAgent().GetValue().Get() == Agent2);
				ENTITY_TEST_EQUAL(TEXT("Possessor should still be Agent1"), PossessableComponent->GetPossessingAgent().GetValue().Get(), Agent1);
				ENTITY_TEST_FALSE(TEXT("PossessableComponent should not appear in Agent2->PossessedEntities"), PossessorComponent2->GetPossessedEntities().Contains(PossessableComponent));
			});

			It("EntityBecomesAvailableAfterUnpossession", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				PossessorComponent1->EndPossess(verse::FExecutionContext::GetActiveContext(), PossessableComponent);
				ENTITY_TEST_TRUE(TEXT("BeginPossess should succeed after previous EndPossess"), TestBeginPossess(PossessorComponent2, PossessableComponent).IsSet());
				ENTITY_TEST_EQUAL(TEXT("New possessor should be Agent2"), PossessableComponent->GetPossessingAgent().GetValue().Get(), Agent2);
			});
		});

		Describe("IsEntityPossessed", [this]()
		{
			It("ReturnsFalseBeforePossession", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				ENTITY_TEST_FALSE(TEXT("IsEntityPossessed should fail before BeginPossess"), PossessorComponent1->GetPossessedEntities().Contains(PossessableComponent));
			});

			It("ReturnsTrueAfterBeginPossess", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				ENTITY_TEST_TRUE(TEXT("IsEntityPossessed should succeed after BeginPossess"), PossessorComponent1->GetPossessedEntities().Contains(PossessableComponent));
			});

			It("ReturnsFalseAfterEndPossess", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				PossessorComponent1->EndPossess(verse::FExecutionContext::GetActiveContext(), PossessableComponent);
				ENTITY_TEST_FALSE(TEXT("IsEntityPossessed should fail after EndPossess"), PossessorComponent1->GetPossessedEntities().Contains(PossessableComponent));
			});

			It("ReturnsFalseForNonPossessor", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);
				ENTITY_TEST_FALSE(TEXT("IsEntityPossessed should fail for Agent2 when Agent1 possesses"), PossessorComponent2->GetPossessedEntities().Contains(PossessableComponent));
			});
		});

		Describe("AgentChangedResult", [this]()
		{
			It("AgentFieldReflectsFullCycle", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				ENTITY_TEST_FALSE(TEXT("Before: Agent should be unset"), PossessableComponent->GetPossessingAgent().IsSet());

				TestBeginPossess(PossessorComponent1, PossessableComponent);
				ENTITY_TEST_TRUE(TEXT("After BeginPossess: Agent should be set"), PossessableComponent->GetPossessingAgent().IsSet());
				ENTITY_TEST_EQUAL(TEXT("After BeginPossess: Agent should be Agent1"), PossessableComponent->GetPossessingAgent().GetValue().Get(), Agent1);

				PossessorComponent1->EndPossess(verse::FExecutionContext::GetActiveContext(), PossessableComponent);
				ENTITY_TEST_FALSE(TEXT("After EndPossess: Agent should be unset"), PossessableComponent->GetPossessingAgent().IsSet());
			});
		});

		Describe("SceneMembershipNotifications", [this]()
		{
			It("AddedFiresOnceWhenEntityEntersScene", [this]()
			{
				FEntityTestHelpers::FEntityTestContext TestContext;
				UWorld* World = TestContext.TestWorld;
				check(World);
				verse::FTransientContentScopeGuard ContentScopeGuard(World);
				verse::entity* Entity = NewObject<verse::entity>(World);
				verse::possessable_component* PossessableComponent = NewObject<verse::possessable_component>(Entity);
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessableComponent }));

				int32 NumAdded = 0;
				const UWorld* WorldAtAdded = nullptr;
				const FDelegateHandle Handle = verse::possessable_component::OnAddedToSceneNative().AddLambda([PossessableComponent, &NumAdded, &WorldAtAdded](verse::possessable_component& Possessable)
				{
					if (&Possessable == PossessableComponent)
					{
						++NumAdded;
						WorldAtAdded = Possessable.GetWorld();
					}
				});
				ON_SCOPE_EXIT
				{
					verse::possessable_component::OnAddedToSceneNative().Remove(Handle);
					FEntityAutomationAccess::Shutdown(Entity, World);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				ENTITY_TEST_EQUAL(TEXT("Nothing fires on initialize"), NumAdded, 0);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				ENTITY_TEST_EQUAL(TEXT("Added fires once when the entity enters the scene"), NumAdded, 1);
				ENTITY_TEST_EQUAL(TEXT("GetWorld() is the scene's world when added fires"), WorldAtAdded, static_cast<const UWorld*>(World));
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				ENTITY_TEST_EQUAL(TEXT("Beginning simulation does not fire added again"), NumAdded, 1);
			});

			It("AddedFiresWhenAddedToEntityAlreadyInScene", [this]()
			{
				FEntityTestHelpers::FEntityTestContext TestContext;
				UWorld* World = TestContext.TestWorld;
				check(World);
				verse::FTransientContentScopeGuard ContentScopeGuard(World);
				verse::entity* Entity = NewObject<verse::entity>(World);
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				verse::possessable_component* PossessableComponent = NewObject<verse::possessable_component>(Entity);
				int32 NumAdded = 0;
				const UWorld* WorldAtAdded = nullptr;
				const FDelegateHandle Handle = verse::possessable_component::OnAddedToSceneNative().AddLambda([PossessableComponent, &NumAdded, &WorldAtAdded](verse::possessable_component& Possessable)
				{
					if (&Possessable == PossessableComponent)
					{
						++NumAdded;
						WorldAtAdded = Possessable.GetWorld();
					}
				});
				ON_SCOPE_EXIT
				{
					verse::possessable_component::OnAddedToSceneNative().Remove(Handle);
					FEntityAutomationAccess::Shutdown(Entity, World);
				};

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessableComponent }));
				ENTITY_TEST_EQUAL(TEXT("Added fires once for a possessable added to a simulating entity"), NumAdded, 1);
				ENTITY_TEST_EQUAL(TEXT("GetWorld() is the scene's world when added fires"), WorldAtAdded, static_cast<const UWorld*>(World));
			});

			It("RemovingFiresWithWorldStillValidWhenEntityLeavesScene", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				int32 NumRemoving = 0;
				const UWorld* WorldAtRemoving = nullptr;
				const FDelegateHandle Handle = verse::possessable_component::OnRemovingFromSceneNative().AddLambda([PossessableComponent, &NumRemoving, &WorldAtRemoving](verse::possessable_component& Possessable)
				{
					if (&Possessable == PossessableComponent)
					{
						++NumRemoving;
						WorldAtRemoving = Possessable.GetWorld();
					}
				});
				ON_SCOPE_EXIT
				{
					verse::possessable_component::OnRemovingFromSceneNative().Remove(Handle);
				};

				FEntityAutomationAccess::NotifyEndSimulation(Entity);
				ENTITY_TEST_EQUAL(TEXT("Ending simulation does not fire removing"), NumRemoving, 0);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				ENTITY_TEST_EQUAL(TEXT("Removing fires once when the entity leaves the scene"), NumRemoving, 1);
				ENTITY_TEST_EQUAL(TEXT("GetWorld() is still the scene's world when removing fires"), WorldAtRemoving, static_cast<const UWorld*>(World));
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});

			It("RemovingFiresOnRemoveFromEntity", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				int32 NumRemoving = 0;
				const FDelegateHandle Handle = verse::possessable_component::OnRemovingFromSceneNative().AddLambda([PossessableComponent, &NumRemoving](verse::possessable_component& Possessable)
				{
					if (&Possessable == PossessableComponent)
					{
						++NumRemoving;
					}
				});
				ON_SCOPE_EXIT
				{
					verse::possessable_component::OnRemovingFromSceneNative().Remove(Handle);
				};

				PossessableComponent->RemoveFromEntity();
				ENTITY_TEST_EQUAL(TEXT("Removing fires once for a possessable removed from an entity that stays in the scene"), NumRemoving, 1);
			});

			It("AddedAndRemovingBalanceOverReAdd", [this]()
			{
				FEntityTestHelpers::FEntityTestContext TestContext;
				UWorld* World = TestContext.TestWorld;
				check(World);
				verse::FTransientContentScopeGuard ContentScopeGuard(World);
				verse::entity* Entity = NewObject<verse::entity>(World);
				verse::possessable_component* PossessableComponent = NewObject<verse::possessable_component>(Entity);
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ PossessableComponent }));

				int32 NumAdded = 0;
				int32 NumRemoving = 0;
				const FDelegateHandle AddedHandle = verse::possessable_component::OnAddedToSceneNative().AddLambda([PossessableComponent, &NumAdded](verse::possessable_component& Possessable)
				{
					NumAdded += (&Possessable == PossessableComponent) ? 1 : 0;
				});
				const FDelegateHandle RemovingHandle = verse::possessable_component::OnRemovingFromSceneNative().AddLambda([PossessableComponent, &NumRemoving](verse::possessable_component& Possessable)
				{
					NumRemoving += (&Possessable == PossessableComponent) ? 1 : 0;
				});
				ON_SCOPE_EXIT
				{
					verse::possessable_component::OnAddedToSceneNative().Remove(AddedHandle);
					verse::possessable_component::OnRemovingFromSceneNative().Remove(RemovingHandle);
					FEntityAutomationAccess::Shutdown(Entity, World);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				ENTITY_TEST_EQUAL(TEXT("Added fires on each scene entry"), NumAdded, 2);
				ENTITY_TEST_EQUAL(TEXT("Removing fires on each scene exit"), NumRemoving, 1);
			});
		});

		Describe("OnEndSimulation", [this]()
		{
			It("AutoUnpossessesWhenSimulationEnds", [this]()
			{
				POSSESSABLE_TEST_HARNESS
				TestBeginPossess(PossessorComponent1, PossessableComponent);

				FEntityAutomationAccess::NotifyEndSimulation(Entity);

				ENTITY_TEST_FALSE(TEXT("PossessableComponent should be auto-unpossessed after OnEndSimulation"), PossessableComponent->GetPossessingAgent().IsSet());
				ENTITY_TEST_FALSE(TEXT("PossessableComponent should be removed from Agent1->PossessedEntities"), PossessorComponent1->GetPossessedEntities().Contains(PossessableComponent));
			});
		});
	}

} // FEntityTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
