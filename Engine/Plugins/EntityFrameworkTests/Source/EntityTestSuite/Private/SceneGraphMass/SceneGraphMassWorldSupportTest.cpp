// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityView.h"
#include "MassEntitySubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "Physics/VerseRigidBody.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassWorldSupport.h"
#include "SceneGraphTestFixtures.h"
#include "SphereLightEntityComponent.h"
#include "UObject/UObjectGlobals.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.WorldSupport"

/**
 * The Mass presentation is only picked in worlds that host a Mass entity manager and the Mass signal subsystem.
 * In editor builds every world type SceneGraph simulates in hosts them except GamePreview, whose type the Mass core leaves out.
 * The PreviewWorld tests cover the editor preview type, which the Mass core supports in editor builds only.
 * A world created while mass.RuntimeSubsystemsEnabled is off hosts none either.
 * With Mass rendering enabled a mesh in either keeps the static mesh implementation and a light keeps its proxy actor.
 * The implementation choice is observable through mesh_component::GetImplementationAs<FMeshEntityComponentImpl>:
 * the static implementation derives from it, the Mass one does not.
 */
namespace SceneGraphMassTests::WorldSupport
{

using namespace SceneGraphTestFixtures;

/**
 * A world created while mass.RuntimeSubsystemsEnabled is off, with its root simulation entity.
 * It has no Mass entity or signal subsystem, and the base Initialize requires the former,
 * so this one resolves the root only and leaves EntityManager null.
 * The base console overrides keep Mass entity creation on, so the fallback is what keeps the entities out of Mass.
 */
struct FSceneGraphWorldWithoutMassFixture : public FSceneGraphGameWorldFixture
{
	bool Initialize(FAutomationTestBase& Test)
	{
		if (!WorldWrapper.CreateTestWorld(EWorldType::EditorPreview))
		{
			Test.AddError(TEXT("Failed to create the test world"));
			return false;
		}
		RootEntity = ResolveRootSimulationEntity(Test, WorldWrapper.GetTestWorld());
		return RootEntity != nullptr;
	}

	// The switch is read when the world creates its subsystems, and again when the first scene entry requests the world's Mass core.
	// So it stays off while the tests use the fixture's world.
	FScopedBoolCVar DisableMassSubsystems{TEXT("mass.RuntimeSubsystemsEnabled"), false};
};

/**
 * A GamePreview world with its root simulation entity, the shape a UMG viewport widget gives its scene.
 * SceneGraph simulates there and the Mass core does not support the type, so it hosts no Mass core and EntityManager stays null.
 */
struct FSceneGraphGamePreviewWorldFixture : public FSceneGraphGameWorldFixture
{
	bool Initialize(FAutomationTestBase& Test)
	{
		if (!WorldWrapper.CreateTestWorld(EWorldType::GamePreview))
		{
			Test.AddError(TEXT("Failed to create the game preview test world"));
			return false;
		}
		RootEntity = ResolveRootSimulationEntity(Test, WorldWrapper.GetTestWorld());
		return RootEntity != nullptr;
	}
};

} // namespace SceneGraphMassTests::WorldSupport

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassWorldWithoutMassMeshKeepsStaticImplementationTest, UE_TEST_NAME_ROOT ".WorldWithoutMassMeshKeepsStaticImplementation"
	, SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassWorldWithoutMassMeshKeepsStaticImplementationTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::WorldSupport;

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphWorldWithoutMassFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_NULL(TEXT("The world has no Mass entity subsystem"), World->GetSubsystem<UMassEntitySubsystem>());

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_FALSE(TEXT("The world does not host Mass entities"), UE::SceneGraphMass::DoesWorldHostMassEntities(Child));
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	UTEST_NOT_NULL(TEXT("The mesh takes the static mesh implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	UTEST_FALSE(TEXT("The entity has no Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	// Removed while the world still has its context, so the render state is not left to the world wrapper's teardown.
	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassWorldWithoutMassLightKeepsProxyActorTest, UE_TEST_NAME_ROOT ".WorldWithoutMassLightKeepsProxyActor"
	, SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassWorldWithoutMassLightKeepsProxyActorTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::WorldSupport;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphWorldWithoutMassFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::sphere_light_component* Light = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(*this, Child);
	if (!Light)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	UTEST_NOT_NULL(TEXT("The proxy light component exists"), Light->GetProxyLightComponent());
	UTEST_FALSE(TEXT("The entity has no Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	// Removed while the world still has its context, so the proxy actor is not left to the world wrapper's teardown.
	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassGameWorldMeshTakesMassImplementationTest, UE_TEST_NAME_ROOT ".GameWorldMeshTakesMassImplementation", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassGameWorldMeshTakesMassImplementationTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_TRUE(TEXT("The game world hosts Mass entities"), UE::SceneGraphMass::DoesWorldHostMassEntities(Child));
	UTEST_FALSE(TEXT("A root entity gets no Mass entity, so it is answered no"), UE::SceneGraphMass::DoesWorldHostMassEntities(Fixture.RootEntity));
	UTEST_FALSE(TEXT("A root entity is answered no for the Mass simulation as well"), UE::SceneGraphMass::DoesWorldHostMassSimulation(Fixture.RootEntity));
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// The other side of the observable the preview tests rely on: the Mass implementation is not a FMeshEntityComponentImpl.
	UTEST_NULL(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());
	UTEST_NOT_NULL(TEXT("The static mesh fragment is contributed"), View.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>());

	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassGamePreviewWorldMeshKeepsStaticImplementationTest
	, UE_TEST_NAME_ROOT ".GamePreviewWorldMeshKeepsStaticImplementation"
	, SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassGamePreviewWorldMeshKeepsStaticImplementationTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::WorldSupport;

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphGamePreviewWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_NULL(TEXT("The game preview world has no Mass entity subsystem"), World->GetSubsystem<UMassEntitySubsystem>());

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_FALSE(TEXT("The game preview world does not host Mass entities"), UE::SceneGraphMass::DoesWorldHostMassEntities(Child));
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_NOT_NULL(TEXT("The mesh takes the static mesh implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassGamePreviewWorldBodyInitializesWithoutMassTest, UE_TEST_NAME_ROOT ".GamePreviewWorldBodyInitializesWithoutMass"
	, SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassGamePreviewWorldBodyInitializesWithoutMassTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::WorldSupport;

	// The console variable is deliberately on: what keeps the direct initialization is the world hosting no Mass.
	FScopedBoolCVar EnableBodyInitializationInMass{UE::SceneGraphConfig::MassBodyInstancesInitializationEnabledCVarName, true};
	FScopedBoolCVar DisableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, false};
	FSceneGraphGamePreviewWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const verse::FVerseRigidBody* RigidBody = MeshComponent->GetVerseRigidBody();
	UTEST_NOT_NULL(TEXT("The mesh has a rigid body"), RigidBody);
	UTEST_TRUE(TEXT("The body is initialized directly, with no Mass processor to complete it"), RigidBody->HasPhysicsBody());

	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
