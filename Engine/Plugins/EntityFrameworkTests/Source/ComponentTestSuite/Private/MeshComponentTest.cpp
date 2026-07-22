// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "SimulationEntity.h"
#include "MeshEntityComponent.h"

#define LOCTEXT_NAMESPACE "MeshComponentTest"

#if WITH_AUTOMATION_WORKER

namespace FMeshComponentTest
{
	BEGIN_DEFINE_SPEC(FMeshComponentTestFixture, "SceneGraph.Entity.Component.MeshComponent", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		FEntityTestHelpers::FEntityTestContext* TestContext = nullptr;
		UWorld* World = nullptr;
		verse::entity* Entity = nullptr;
	END_DEFINE_SPEC(FMeshComponentTestFixture)

	void FMeshComponentTestFixture::Define()
	{
		BeforeEach([this]()
		{
			TestContext = new FEntityTestHelpers::FEntityTestContext();
			World = TestContext->TestWorld;
			Entity = NewObject<verse::entity>(World);

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
		});

		AfterEach([this]()
		{
			FEntityTestHelpers::RemoveTedsEntityData(Entity);
			FEntityAutomationAccess::Shutdown(Entity, World);
			Entity = nullptr;
			World = nullptr;

			delete TestContext;
			TestContext = nullptr;

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("IsEnabled", [this]()
		{
			It("ReturnsStatusBeforeBeingAddedToParentEntity", [this]()
			{
				verse::mesh_component* MeshComp = NewObject<verse::mesh_component>(Entity);
				ENTITY_TEST_EQUAL("IsEnabled defaults to true", TOptional<EVerseTrue>{EVerseTrue::Value}, MeshComp->IsEnabled());

				MeshComp->Disable();
				ENTITY_TEST_EQUAL("IsEnabled should be false", TOptional<EVerseTrue>{}, MeshComp->IsEnabled());

				MeshComp->Enable();
				ENTITY_TEST_EQUAL("IsEnabled should be true", TOptional<EVerseTrue>{EVerseTrue::Value}, MeshComp->IsEnabled());
			});
		});
	}

} // FMeshComponentTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
