// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AutoRTFM/Testing.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Misc/ScopedCVar.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "ScenePrivate.h"
#include "StateStream/StateStreamGameInterface.h"
#include "UObject/Package.h"
#include "VolumetricCloudRendering.h"

// A cloud reaches the renderer through its entity, created and written at commit from within a transaction: an aborted
// registration or material change never reaches the stream.

AUTORTFM_DISABLE static void UpdateCloudScene(FScene* const Scene)
{
	FScopedCVar<int32> AsyncLightSetupDisabled(TEXT("r.GPUScene.Lights.AsyncSetup"), 0, TEXT("AutoRTFMSceneVolumetricCloudTests"));
	ENQUEUE_SCENE_UPDATE(AutoRTFMSceneVolumetricCloudUpdate, Scene)([Scene](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList);
		SceneData::FSyncScope SceneDataSyncScope(SceneData::FDependencyManager::GetGlobal());
		Scene->UpdateAllPrimitiveSceneInfos(GraphBuilder, EUpdateAllPrimitiveSceneInfosAsyncOps::None);
		GraphBuilder.Execute();
	});
	FlushRenderingCommands();
}

AUTORTFM_DISABLE static bool HasCloud(FScene* const Scene)
{
	bool bHasCloud = false;
	ENQUEUE_RENDER_COMMAND(AutoRTFMSceneVolumetricCloudRead)([Scene, &bHasCloud](FRHICommandListImmediate&)
	{
		bHasCloud = Scene->GetExtension<FVolumetricCloudSceneExtension>().HasVolumetricCloud();
	});
	FlushRenderingCommands();
	return bHasCloud;
}

AUTORTFM_DISABLE static void CleanupCloudWorld(UWorld* const World)
{
	FScopedCVar<int32> AsyncLightSetupDisabled(TEXT("r.GPUScene.Lights.AsyncSetup"), 0, TEXT("AutoRTFMSceneVolumetricCloudTests"));
	FlushRenderingCommands();
	World->CleanupWorld();
	World->Scene->Release();
	World->Scene = nullptr;
	FlushRenderingCommands();
}

TEST_CASE_NAMED(FAutoRTFMSceneVolumetricCloudTests, "AutoRTFM.Scene.VolumetricCloud",
	"[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	REQUIRE(GIsRHIInitialized && (GDynamicRHI != nullptr));

	UWorld* World = nullptr;
	FScene* Scene = nullptr;
	bool bHasStateStream = false;
	UMaterialInterface* SurfaceMaterial = nullptr;

	UE_AUTORTFM_OPEN
	{
		World = NewObject<UWorld>(GetTransientPackage());
		// Initialized untyped: a game world would create the Mass subsystem, whose cleanup from the abort handler deadlocks on a lock
		// this transaction took in InitializeNewWorld.
		World->InitializeNewWorld(UWorld::InitializationValues()
			.InitializeScenes(false)
			.CreateNavigation(false)
			.CreateAISystem(false)
			.ShouldSimulatePhysics(false));
		// Then a game world: an untyped one renders only in the editor (USceneComponent::ShouldRender), and the test runs outside it.
		World->WorldType = EWorldType::Game;
		// Not FRendererModule::AllocateScene(): under NullRHI it creates FNullScene.
		Scene = new FScene(World, /* bInRequiresHitProxies */ false, /* bInIsEditorScene */ false, /* bCreateFXSystem */ false);
		bHasStateStream = UE::StateStream::GetGameProducer(World) != nullptr;
		SurfaceMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	};

	UE_AUTORTFM_ONABORT(World, Scene, bHasStateStream)
	{
		// The registration and the material change never reached the stream: a scene update finds no cloud to add.
		if (bHasStateStream)
		{
			UpdateCloudScene(Scene);
		}
		CHECK(!HasCloud(Scene));
		CleanupCloudWorld(World);
	};

	UVolumetricCloudComponent* const Cloud = NewObject<UVolumetricCloudComponent>(GetTransientPackage());
	Cloud->RegisterComponentWithWorld(World);
	const bool bCloudRenders = bHasStateStream && Cloud->ShouldRender();
	CHECK(Cloud->HasStateStreamHandle() == (bCloudRenders && !AutoRTFM::IsClosed()));
	Cloud->SetMaterial(SurfaceMaterial);
	Cloud->SetLayerHeight(3.0f);
	CHECK(Cloud->GetMaterial() == SurfaceMaterial);

	// Registered and unregistered within the transaction: the renderer never adds it.
	UVolumetricCloudComponent* const RemovedCloud = NewObject<UVolumetricCloudComponent>(GetTransientPackage());
	RemovedCloud->RegisterComponentWithWorld(World);
	RemovedCloud->SetMaterial(SurfaceMaterial);
	RemovedCloud->UnregisterComponent();
	CHECK(!RemovedCloud->HasStateStreamHandle());

	UE_AUTORTFM_ONCOMMIT(World, Scene, Cloud, bHasStateStream, bCloudRenders)
	{
		CHECK(Cloud->HasStateStreamHandle() == bCloudRenders);
		if (bHasStateStream)
		{
			UpdateCloudScene(Scene);
			CHECK(HasCloud(Scene) == bCloudRenders);
		}
		Cloud->UnregisterComponent();
		if (bHasStateStream)
		{
			UpdateCloudScene(Scene);
		}
		CHECK(!HasCloud(Scene));
		CleanupCloudWorld(World);
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
