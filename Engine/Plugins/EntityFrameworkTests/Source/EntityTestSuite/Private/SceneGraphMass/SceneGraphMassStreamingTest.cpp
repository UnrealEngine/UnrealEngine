// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ContentStreaming.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MeshDrawCommandStatsDefines.h"
#include "MeshEntityComponent.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassPrimitiveRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "SceneGraphMassCVarNames.h"
#include "Streaming/SimpleStreamableAssetManager.h"
#include "SceneGraphTestFixtures.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass"

// The Streaming scenario covers the registration of a Mass mesh primitive with the render asset streamer:
// attached once its proxy is in the scene, reporting the bounds it published, kept across a rebuild and detached on release.
// The MeshDrawCommandStats scenario covers the category a mesh_component sets reaching the visualization fragment the proxy reads it from.
namespace SceneGraphMassTests::Streaming
{

using SceneGraphTestFixtures::CreateProcessorByPath;
using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::RunProcessor;
using SceneGraphTestFixtures::WorldTestFlags;

//-----------------------------------------------------------------------------
// Without the registration, a platform that streams meshes keeps every Mass mesh at its always-resident lowest LOD.
// The streamer keeps the primitive across proxy rebuilds and drops it when the destroy path releases the helper.
// Only a rendering RHI creates a proxy, so under NullRHI the scenario reports that it observed nothing.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassStreamingRegistrationTest, TEST_NAME_ROOT ".Streaming.PrimitiveRegistersWithStreamer", WorldTestFlags)
bool FSceneGraphMassStreamingRegistrationTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	// Pinned before the mesh child is created: the implementation is picked when the component initializes.
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	if (!Fixture.CreateDetachedMeshChild(*this, Child))
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the mesh child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// Driven through the executor rather than world ticks: the test world does not tick.
	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassSetupRenderStateProcessor"));
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassCreateRenderStateProcessor"));
	if (SetupProcessor == nullptr || CreateProcessor == nullptr)
	{
		return false;
	}
	RunProcessor(Fixture, SetupProcessor);
	RunProcessor(Fixture, CreateProcessor);

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No rendering RHI: no proxy is created, so the registration is not observed"));
		return true;
	}

	FStreamingManagerCollection* StreamingManager = IStreamingManager::Get_Concurrent();
	if (StreamingManager == nullptr || !StreamingManager->IsRenderAssetStreamingEnabled(EStreamableRenderAssetType::None))
	{
		AddInfo(TEXT("No render asset streamer: the registration is not observed"));
		return true;
	}

	// Both configurations make NotifyPrimitiveUpdated_Concurrent a no-op, so nothing attaches.
	bool bUseDynamicStreaming = true;
	GConfig->GetBool(TEXT("TextureStreaming"), TEXT("UseDynamicStreaming"), bUseDynamicStreaming, GEngineIni);
	if (FSimpleStreamableAssetManager::IsEnabled() || !bUseDynamicStreaming)
	{
		AddInfo(TEXT("The streamer does not register dynamic primitives in this configuration: the registration is not observed"));
		return true;
	}

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is built"), View.IsValid());
	FMassPrimitiveRenderStateFragment* RenderStateFragment = View.GetFragmentDataPtr<FMassPrimitiveRenderStateFragment>();
	UTEST_TRUE(TEXT("The mesh carries a primitive render-state helper"), RenderStateFragment != nullptr && RenderStateFragment->HasRenderStateHelper());
	FMassPrimitiveRenderStateHelper& Helper = RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();

#if WITH_EDITOR
	// PSO precaching never delays a proxy in the editor, so the single create pass must have created it.
	UTEST_TRUE(TEXT("The create pass created the proxy"), Helper.IsRenderStateCreated());
#else
	// Outside the editor, PSO precaching can delay the proxy past this single create pass.
	// The primitive attaches once the proxy exists.
	if (!Helper.IsRenderStateCreated())
	{
		AddInfo(TEXT("The proxy is not created yet (delayed by PSO precaching): the registration is not observed"));
		return true;
	}
#endif // WITH_EDITOR
	UTEST_TRUE(TEXT("The created primitive is attached to the streamer"), Helper.GetStreamingState().IsAttachedToStreamingManager());

	FBoxSphereBounds& EntityBounds = View.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds;
	const FBoxSphereBounds CreationBounds = EntityBounds;
	UTEST_TRUE(TEXT("The bounds the streamer reads are the ones published at creation"),
		Helper.GetBounds().Origin.Equals(CreationBounds.Origin) && FMath::IsNearlyEqual(Helper.GetBounds().SphereRadius, CreationBounds.SphereRadius));

	// The streamer reads the bounds from its async task, so a fragment write that is not published yet must not reach it.
	EntityBounds.Origin += FVector(1000.0, 0.0, 0.0);
	UTEST_TRUE(TEXT("An unpublished fragment change leaves the bounds the streamer reads untouched"), Helper.GetBounds().Origin.Equals(CreationBounds.Origin));
	EntityBounds = CreationBounds;

	Helper.DestroyRenderState();
	UTEST_TRUE(TEXT("A proxy rebuild keeps the primitive attached to the streamer"), Helper.GetStreamingState().IsAttachedToStreamingManager());

	Helper.OnReleased();
	UTEST_FALSE(TEXT("Releasing the helper detaches the primitive from the streamer"), Helper.GetStreamingState().IsAttachedToStreamingManager());

	return true;
}

#if MESH_DRAW_COMMAND_STATS
//-----------------------------------------------------------------------------
// Projects budget their triangles by mesh draw command stats category (Coronado's Environment.* budgets).
// The Mass proxy reads the category from the visualization fragment,
// so a category set on a live mesh, a change, and a reset to none all have to land there.
// The setters run once the mesh is in the scene, as Coronado's tag applies them.
// The implementation stores the category, as the component path does.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMeshDrawCommandStatsCategoryTest, TEST_NAME_ROOT ".MeshDrawCommandStats.CategoryReachesVisualizationFragment", WorldTestFlags)
bool FSceneGraphMassMeshDrawCommandStatsCategoryTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	// Pinned before the mesh child is created: the implementation is picked when the component initializes.
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	FSceneGraphMassTestFixture Fixture;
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

	UTEST_TRUE(TEXT("Adding the mesh child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FMassVisualizationMeshFragment* DefaultFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>();
	UTEST_NOT_NULL(TEXT("The visible mesh carries a visualization fragment"), DefaultFragment);
	UTEST_TRUE(TEXT("A mesh without a category leaves the fragment's category empty"), DefaultFragment->MeshDrawCommandStatsCategory.IsNone());

	// Re-read after every change: the fragment swap moves the entity to another archetype.
	const FName TaggedCategory(TEXT("Environment.Tagged"));
	MeshComponent->SetMeshDrawCommandStatsCategory(TaggedCategory);
	const FMassVisualizationMeshFragment* TaggedFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>();
	UTEST_NOT_NULL(TEXT("The tagged mesh still carries a visualization fragment"), TaggedFragment);
	UTEST_EQUAL(TEXT("A category set on the live mesh reaches the fragment"), TaggedFragment->MeshDrawCommandStatsCategory, TaggedCategory);

	const FName LiveCategory(TEXT("Environment.Live"));
	MeshComponent->SetMeshDrawCommandStatsCategory(LiveCategory);
	const FMassVisualizationMeshFragment* LiveFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>();
	UTEST_NOT_NULL(TEXT("The retagged mesh still carries a visualization fragment"), LiveFragment);
	UTEST_EQUAL(TEXT("A category changed on the live mesh reaches the fragment"), LiveFragment->MeshDrawCommandStatsCategory, LiveCategory);

	MeshComponent->SetMeshDrawCommandStatsCategory(NAME_None);
	const FMassVisualizationMeshFragment* ResetFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>();
	UTEST_NOT_NULL(TEXT("The reset mesh still carries a visualization fragment"), ResetFragment);
	UTEST_TRUE(TEXT("Resetting the category clears it on the fragment, so the proxy reports the Mass default"), ResetFragment->MeshDrawCommandStatsCategory.IsNone());

	return true;
}
#endif // MESH_DRAW_COMMAND_STATS

} // namespace SceneGraphMassTests::Streaming

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
