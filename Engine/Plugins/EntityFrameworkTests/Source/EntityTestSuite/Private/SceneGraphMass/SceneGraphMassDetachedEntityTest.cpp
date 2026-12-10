// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "EntityCommonFragments.h"
#include "EntityMassHelper.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassEngineTypes.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "SceneGraphTestFixtures.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Detached"

// A detached Mass entity stands for a SceneGraph entity that is not loaded: no verse::entity owns it, and it is created from values.
// The Lifecycle scenario covers its creation, grouping, transform update and destruction.
namespace SceneGraphMassTests::Detached
{

using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;
using UE::SceneGraphAPI::Mass::FDetachedMassEntityDesc;
using UE::SceneGraphAPI::Mass::FDetachedMassEntitySharedDesc;

static FDetachedMassEntityDesc MakeDesc(const FTransform& Transform, const UStaticMesh* StaticMesh, const bool bCastShadow)
{
	const TSharedRef<FDetachedMassEntitySharedDesc> Shared = MakeShared<FDetachedMassEntitySharedDesc>();
	Shared->ConstSharedFragments.Add(FInstancedStruct::Make(FMassStaticMeshFragment(StaticMesh)));
	FMassVisualizationMeshFragment Visualization;
	Visualization.CastShadow = bCastShadow;
	Shared->ConstSharedFragments.Add(FInstancedStruct::Make(Visualization));

	FDetachedMassEntityDesc Desc;
	Desc.Fragments.Add(FInstancedStruct::Make(FTransformFragment(Transform)));
	Desc.Shared = Shared;
	return Desc;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassDetachedLifecycleTest, TEST_NAME_ROOT ".Lifecycle", WorldTestFlags)
bool FSceneGraphMassDetachedLifecycleTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, SceneGraphTestFixtures::CubeMeshAssetPath);
	UTEST_NOT_NULL(TEXT("The engine cube loads"), CubeMesh);

	// Two entities with the same composition and shared values, and one whose visualization differs
	const FTransform SecondTransform(FQuat::Identity, FVector(1.0, 2.0, 3.0));
	const FDetachedMassEntityDesc Descs[] =
	{
		MakeDesc(Fixture.InitialTransform, CubeMesh, /*bCastShadow*/ true),
		MakeDesc(SecondTransform, CubeMesh, /*bCastShadow*/ true),
		MakeDesc(Fixture.InitialTransform, CubeMesh, /*bCastShadow*/ false),
	};

	TArray<FMassEntityHandle> Handles;
	UTEST_TRUE(TEXT("Detached entities are created outside Mass processing"), UE::SceneGraphAPI::Mass::CreateDetachedMassEntities(World, Descs, Handles));
	UTEST_EQUAL(TEXT("One handle per desc"), Handles.Num(), 3);
	for (const FMassEntityHandle Handle : Handles)
	{
		UTEST_TRUE(TEXT("Every detached entity is built"), Fixture.EntityManager->IsEntityValid(Handle) && Fixture.EntityManager->IsEntityBuilt(Handle));
	}

	// The values land on the entities, and nothing links them to a verse::entity
	const FMassEntityView FirstView(*Fixture.EntityManager, Handles[0]);
	const FMassEntityView SecondView(*Fixture.EntityManager, Handles[1]);
	const FMassEntityView ThirdView(*Fixture.EntityManager, Handles[2]);
	UTEST_TRUE(TEXT("The first entity holds its transform"), FirstView.GetFragmentData<FTransformFragment>().GetTransform().Equals(Fixture.InitialTransform));
	UTEST_TRUE(TEXT("The second entity holds its transform"), SecondView.GetFragmentData<FTransformFragment>().GetTransform().Equals(SecondTransform));
	UTEST_NULL(TEXT("A detached entity has no verse entity fragment"), FirstView.GetFragmentDataPtr<FVerseEntityFragment>());
	UTEST_TRUE(TEXT("The static mesh is shared"), FirstView.GetConstSharedFragmentData<FMassStaticMeshFragment>().Mesh.Get() == CubeMesh);

	// Grouped like a creation batch: equal shared values are one instance and one chunk, different ones are not
	UTEST_TRUE(TEXT("Entities with the same shared values share a chunk"), SceneGraphTestFixtures::DoEntitiesShareAChunk(*Fixture.EntityManager, Handles[0], Handles[1]));
	UTEST_FALSE(TEXT("An entity with another visualization is in another chunk"), SceneGraphTestFixtures::DoEntitiesShareAChunk(*Fixture.EntityManager, Handles[0], Handles[2]));
	UTEST_TRUE(TEXT("Equal visualization values are the same interned instance")
		, FirstView.GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>() == SecondView.GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>());
	UTEST_FALSE(TEXT("The third entity does not cast shadows"), static_cast<bool>(ThirdView.GetConstSharedFragmentData<FMassVisualizationMeshFragment>().CastShadow));

	// A transform update writes the fragment in place
	const TPair<FMassEntityHandle, FTransform> Updates[] = {{Handles[0], Fixture.UpdatedTransform}};
	UTEST_TRUE(TEXT("Transforms are written outside Mass processing"), UE::SceneGraphAPI::Mass::SetDetachedMassEntityTransforms(World, Updates));
	UTEST_TRUE(TEXT("The first entity holds its new transform")
		, FMassEntityView(*Fixture.EntityManager, Handles[0]).GetFragmentData<FTransformFragment>().GetTransform().Equals(Fixture.UpdatedTransform));

	// The destroy is deferred to the next command flush, and tolerates unset and stale handles
	TArray<FMassEntityHandle> HandlesToDestroy = Handles;
	HandlesToDestroy.Add(FMassEntityHandle());
	UE::SceneGraphAPI::Mass::DestroyDetachedMassEntities(World, HandlesToDestroy);
	Fixture.EntityManager->FlushCommands();
	for (const FMassEntityHandle Handle : Handles)
	{
		UTEST_FALSE(TEXT("Every detached entity is destroyed"), Fixture.EntityManager->IsEntityValid(Handle));
	}
	UE::SceneGraphAPI::Mass::DestroyDetachedMassEntities(World, HandlesToDestroy);
	Fixture.EntityManager->FlushCommands();

	return true;
}

} // namespace SceneGraphMassTests::Detached

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
