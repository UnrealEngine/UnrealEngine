// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityView.h"
#include "MeshEntityComponent.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Misc/App.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Editor"

/**
 * A mesh reimport clears the mesh's render data inside a FStaticMeshComponentRecreateRenderStateContext,
 * as UInterchangeStaticMeshFactory::BeginImportAsset_GameThread does.
 * The context's destructor recreates the render state of every user it tore down,
 * so a Mass helper is asked for a proxy while the mesh has no render data.
 * The context only tears down users with a proxy, which NullRHI never creates, so the test needs a rendering RHI.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMeshReimportRebuildsRenderStateTest, UE_TEST_NAME_ROOT ".MeshReimportRebuildsRenderState"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassMeshReimportRebuildsRenderStateTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No rendering RHI: no proxy is ever created, so the recreate context tears nothing down and the test is skipped"));
		return true;
	}

	// Pinned so the mesh takes the per-entity primitive path, whose create pass leaves a tag the test can observe.
	FScopedBoolCVar MassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FScopedBoolCVar AutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Editor))
	{
		return false;
	}

	// The reimport clears the mesh's render data, so it runs on a transient copy rather than on the shared engine cube.
	UStaticMesh* EngineCube = LoadObject<UStaticMesh>(nullptr, CubeMeshAssetPath);
	UTEST_NOT_NULL(TEXT("The engine cube loads"), EngineCube);
	UStaticMesh* Mesh = DuplicateObject<UStaticMesh>(EngineCube, GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), TEXT("ReimportedCube")));
	Mesh->Build(/*bInSilent*/true);
	FStaticMeshCompilingManager::Get().FinishAllCompilation();
	UTEST_TRUE(TEXT("The copy has render data before the reimport"), Mesh->AreRenderingResourcesInitialized());

	verse::entity* MeshEntity = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedChildWith<verse::mesh_component>(*this, MeshEntity);
	if (MeshComponent == nullptr || !BindStaticMesh(*this, MeshComponent, *Mesh->GetPathName()))
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ MeshEntity }));

	// Driven through the executor rather than world ticks: the test world does not tick.
	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassSetupRenderStateProcessor"));
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassCreateRenderStateProcessor"));
	if (SetupProcessor == nullptr || CreateProcessor == nullptr)
	{
		return false;
	}
	const auto RunCreatePasses = [&Fixture, SetupProcessor, CreateProcessor]()
	{
		RunProcessor(Fixture, SetupProcessor);
		RunProcessor(Fixture, CreateProcessor);
	};
	const auto HasCreatedTag = [MeshEntity]()
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(MeshEntity);
		return View.IsValid() && View.HasTag<FMassSceneProxyCreatedTag>();
	};

	RunCreatePasses();
	UTEST_TRUE(TEXT("The create pass gave the mesh a proxy before the reimport"), HasCreatedTag());

	{
		FStaticMeshComponentRecreateRenderStateContext RecreateContext(Mesh, /*InUnbuildLighting*/true, /*InRefreshBounds*/true);
		Mesh->ReleaseResources();
		Mesh->ReleaseResourcesFence.Wait();
		Mesh->SetRenderData(nullptr);
	}
	UTEST_FALSE(TEXT("The recreate without render data left the entity for the create pass to retry"), HasCreatedTag());

	RunCreatePasses();
	UTEST_FALSE(TEXT("The create pass waits while the mesh has no render data"), HasCreatedTag());

	Mesh->Build(/*bInSilent*/true);
	FStaticMeshCompilingManager::Get().FinishAllCompilation();
	UTEST_TRUE(TEXT("The rebuild restored the render data"), Mesh->AreRenderingResourcesInitialized());

	RunCreatePasses();
	UTEST_TRUE(TEXT("The create pass rebuilt the proxy once the mesh had render data again"), HasCreatedTag());

	UTEST_TRUE(TEXT("Destroying the world succeeds"), Fixture.WorldWrapper.DestroyTestWorld(false));
	return true;
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
