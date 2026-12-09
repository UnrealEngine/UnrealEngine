// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		// The mesh_component here is never added to its entity, so it has no rigid body and no Mass entity and
		// only the stored value can be checked. SceneGraph.Physics.Editor covers it on a real in-scene mesh.
		Describe("CanAffectNavigation", [this]()
		{
			It("DefaultsToTrue", [this]()
			{
				verse::mesh_component* MeshComp = NewObject<verse::mesh_component>(Entity);
				ENTITY_TEST_TRUE("CanAffectNavigation defaults to true", MeshComp->CanAffectNavigation());
			});

			// SetCanAffectNavigation only runs with server code, so on a client target it is a no-op and there
			// is no value change to observe. Navigation is generated server-side only.
#if WITH_SERVER_CODE
			It("SetterRoundTripsBeforeBeingAddedToParentEntity", [this]()
			{
				verse::mesh_component* MeshComp = NewObject<verse::mesh_component>(Entity);

				MeshComp->SetCanAffectNavigation(Eaccessor{}, false);
				ENTITY_TEST_FALSE("CanAffectNavigation should be false", MeshComp->CanAffectNavigation());

				MeshComp->SetCanAffectNavigation(Eaccessor{}, true);
				ENTITY_TEST_TRUE("CanAffectNavigation should be true again", MeshComp->CanAffectNavigation());
			});

			It("IsIndependentOfCollidable", [this]()
			{
				verse::mesh_component* MeshComp = NewObject<verse::mesh_component>(Entity);

				// Clearing CanAffectNavigation must not touch Collidable: the mesh keeps blocking movement,
				// it just stops contributing geometry to the navmesh.
				MeshComp->SetCanAffectNavigation(Eaccessor{}, false);
				ENTITY_TEST_TRUE("Collidable should still be true", MeshComp->IsCollidable());

				MeshComp->SetCollidable(Eaccessor{}, false);
				ENTITY_TEST_FALSE("CanAffectNavigation should still be false", MeshComp->CanAffectNavigation());
			});
#endif // WITH_SERVER_CODE
		});
	}

} // FMeshComponentTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
