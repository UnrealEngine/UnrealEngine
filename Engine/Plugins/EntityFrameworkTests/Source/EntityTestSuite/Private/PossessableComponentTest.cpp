// Copyright Epic Games, Inc. All Rights Reserved.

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
