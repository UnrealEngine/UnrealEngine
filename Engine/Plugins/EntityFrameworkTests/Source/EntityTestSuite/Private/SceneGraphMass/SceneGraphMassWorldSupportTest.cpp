// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityView.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "Misc/Optional.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassWorldSupport.h"
#include "SceneGraphTestFixtures.h"
#include "SphereLightEntityComponent.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.WorldSupport"

/**
 * The Mass presentation is only picked in worlds that host a Mass entity manager and the Mass signal subsystem.
 * An asset editor preview world (the prefab editor viewport, a thumbnail) has no signal subsystem,
 * and only the prefab editor forces the entity subsystem in,
 * so with Mass rendering enabled a mesh there keeps the static mesh implementation and a light keeps its proxy actor.
 * The implementation choice is observable through mesh_component::GetImplementationAs<FMeshEntityComponentImpl>:
 * the static implementation derives from it, the Mass one does not.
 */
namespace SceneGraphMassTests::WorldSupport
{

using namespace SceneGraphTestFixtures;

/** Which Mass subsystems the preview world is created with. */
enum class EPreviewWorldMassSubsystems : uint8
{
	/** None, the shape FPreviewScene gives a thumbnail. */
	None,
	/** The entity subsystem alone, forced in the way the prefab editor toolkit does it. */
	EntitySubsystemForced,
};

/**
 * An EditorPreview world with its root simulation entity, the shape FPreviewScene gives an asset editor.
 * By default it has no Mass subsystems, which the base Initialize requires,
 * so this one resolves the root only and leaves EntityManager null.
 * The base console overrides keep Mass entity creation on, so the fallback and not the kill switch is what keeps Mass out of the preview world.
 * EntitySubsystemForced creates the world the way the prefab editor toolkit does,
 * with the entity subsystem forced in and every other Mass subsystem still out.
 */
struct FSceneGraphPreviewWorldFixture : public FSceneGraphGameWorldFixture
{
	bool Initialize(FAutomationTestBase& Test, const EPreviewWorldMassSubsystems Subsystems = EPreviewWorldMassSubsystems::None)
	{
		bool bCreated = false;
		{
			TOptional<UMassEntitySubsystem::FScopedAllowCreationForWorld> AllowEntitySubsystem;
			if (Subsystems == EPreviewWorldMassSubsystems::EntitySubsystemForced)
			{
				AllowEntitySubsystem.Emplace();
			}
			bCreated = WorldWrapper.CreateTestWorld(EWorldType::EditorPreview);
		}
		if (!bCreated)
		{
			Test.AddError(TEXT("Failed to create the preview test world"));
			return false;
		}
		RootEntity = ResolveRootSimulationEntity(Test, WorldWrapper.GetTestWorld());
		return RootEntity != nullptr;
	}
};

} // namespace SceneGraphMassTests::WorldSupport

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassPreviewWorldMeshKeepsStaticImplementationTest, UE_TEST_NAME_ROOT ".PreviewWorldMeshKeepsStaticImplementation", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassPreviewWorldMeshKeepsStaticImplementationTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::WorldSupport;

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphPreviewWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_NULL(TEXT("The preview world has no Mass entity subsystem"), World->GetSubsystem<UMassEntitySubsystem>());
	UTEST_FALSE(TEXT("The preview world does not host Mass entities"), UE::SceneGraphMass::DoesWorldHostMassEntities(Fixture.RootEntity));

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	UTEST_NOT_NULL(TEXT("The mesh takes the static mesh implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	UTEST_FALSE(TEXT("The entity has no Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	// Removed while the world still has its context, so the render state is not left to the world wrapper's teardown.
	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassPreviewWorldWithEntitySubsystemMeshKeepsStaticImplementationTest, UE_TEST_NAME_ROOT ".PreviewWorldWithEntitySubsystemMeshKeepsStaticImplementation", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassPreviewWorldWithEntitySubsystemMeshKeepsStaticImplementationTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::WorldSupport;

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphPreviewWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EPreviewWorldMassSubsystems::EntitySubsystemForced))
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_NOT_NULL(TEXT("The preview world has a Mass entity subsystem"), World->GetSubsystem<UMassEntitySubsystem>());
	UTEST_NULL(TEXT("The preview world has no Mass signal subsystem"), World->GetSubsystem<UMassSignalSubsystem>());
	UTEST_FALSE(TEXT("The preview world does not host Mass entities"), UE::SceneGraphMass::DoesWorldHostMassEntities(Fixture.RootEntity));

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	UTEST_NOT_NULL(TEXT("The mesh takes the static mesh implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	// The static implementation publishes the mesh asset as data for other consumers.
	// Only the Mass implementation publishes the visualization fragment the presentation renders from.
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The forced entity manager gives the entity a Mass representation"), View.IsValid());
	UTEST_NOT_NULL(TEXT("The static mesh fragment is published as data"), View.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>());
	UTEST_NULL(TEXT("No visualization mesh fragment is published"), View.GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>());

	// Removed while the world still has its context, so the render state is not left to the world wrapper's teardown.
	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassPreviewWorldLightKeepsProxyActorTest, UE_TEST_NAME_ROOT ".PreviewWorldLightKeepsProxyActor", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassPreviewWorldLightKeepsProxyActorTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::WorldSupport;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphPreviewWorldFixture Fixture;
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

	UTEST_TRUE(TEXT("The game world hosts Mass entities"), UE::SceneGraphMass::DoesWorldHostMassEntities(Fixture.RootEntity));

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// The other side of the observable the preview tests rely on: the Mass implementation is not a FMeshEntityComponentImpl.
	UTEST_NULL(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());
	UTEST_NOT_NULL(TEXT("The static mesh fragment is contributed"), View.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>());

	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
