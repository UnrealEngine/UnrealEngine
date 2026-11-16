// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/TestHarnessAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AutoRTFM/Testing.h"
#include "Components/PointLightComponent.h"
#include "Engine/World.h"
#include "Misc/ScopedCVar.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "ScenePrivate.h"
#include "StateStream/StateStreamGameInterface.h"
#include "UObject/Package.h"

// A light reaches the renderer through its light state stream entity: registering the component creates the entity
// and builds the proxy, unregistering releases it, and the renderer adds and removes the light when a scene update
// consumes the stream (FLightSceneExtension). Under NullRHI the world has no state stream, so registration builds
// and deletes the proxy without an entity. Inside a transaction the stream is written at commit.

AUTORTFM_DISABLE static void UpdateScene(FScene* const Scene)
{
	// See Cleanup: the synchronous light upload path checks for zero scatters before any shader lookup.
	FScopedCVar<int32> AsyncLightSetupDisabled(TEXT("r.GPUScene.Lights.AsyncSetup"), 0, TEXT("AutoRTFMSceneLightsTests"));

	ENQUEUE_SCENE_UPDATE(AutoRTFMSceneLightsUpdate, Scene)([Scene](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList);
		SceneData::FSyncScope SceneDataSyncScope(SceneData::FDependencyManager::GetGlobal());
		Scene->UpdateAllPrimitiveSceneInfos(GraphBuilder, EUpdateAllPrimitiveSceneInfosAsyncOps::None);
		GraphBuilder.Execute();
	});
	FlushRenderingCommands();
}

AUTORTFM_DISABLE static void Cleanup(UWorld* const World, FScene* const Scene)
{
	// A light added and removed again leaves nothing to upload, but the asynchronous light path still looks up its
	// scatter global shader before learning that, and the NullRHI test runner has no global shader map. Keep the
	// synchronous path for both render-thread flushes, so it checks for zero scatters before any shader lookup.
	FScopedCVar<int32> AsyncLightSetupDisabled(TEXT("r.GPUScene.Lights.AsyncSetup"), 0, TEXT("AutoRTFMSceneLightsTests"));

	// Drain the scene's pending work before releasing it, then drain the release command that deletes it. The
	// release runs a last scene update, which consumes whatever the light state stream still holds.
	FlushRenderingCommands();

	World->CleanupWorld();
	World->Scene->Release();
	World->Scene = nullptr;

	FlushRenderingCommands();
}

TEST_CASE_NAMED(FAutoRTFMSceneLightsTests, "AutoRTFM.Scene.Lights", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	REQUIRE(GIsRHIInitialized && (GDynamicRHI != nullptr));

	UWorld* World = nullptr;
	FScene* Scene = nullptr;
	bool bHasStateStream = false;

	// `FScene` is explicitly disabled from being created within a transaction, and since it modifies the `UWorld`
	UE_AUTORTFM_OPEN
	{
		World = NewObject<UWorld>(GetTransientPackage());
		World->InitializeNewWorld(UWorld::InitializationValues()
			.InitializeScenes(false)
			.CreateNavigation(false)
			.CreateAISystem(false)
			.ShouldSimulatePhysics(false));

		// Do not use FRendererModule::AllocateScene(): under NullRHI it creates FNullScene.
		// Constructing FScene directly exercises the renderer implementation.
		Scene = new FScene(World, /* bInRequiresHitProxies */ false, /* bInIsEditorScene */ false, /* bCreateFXSystem */ false);
		bHasStateStream = UE::StateStream::GetGameProducer(World) != nullptr;
	};

	UE_AUTORTFM_ONABORT(World, Scene, bHasStateStream)
	{
		// The registrations never reached the stream: a scene update finds no light to add.
		if (bHasStateStream)
		{
			UpdateScene(Scene);
		}
		CHECK(!World->Scene->HasAnyLights());
		Cleanup(World, Scene);
	};

	CHECK(World->Scene == Scene);

	// Added: registering creates the light's entity and builds its proxy into it.
	UPointLightComponent* const Light = NewObject<UPointLightComponent>(GetTransientPackage());
	Light->RegisterComponentWithWorld(World);

	CHECK(Light->GetWorld() == World);
	// A world without a type only renders in the editor (USceneComponent::ShouldRender).
	const bool bLightRenders = bHasStateStream && Light->ShouldRender();
	// The proxy is built now, and the rollback frees it on abort; the entity is created at commit.
	CHECK(Light->GetStateStreamHandle().IsHandleValid() == (bLightRenders && !AutoRTFM::IsClosed()));
	CHECK((Light->SceneProxy != nullptr) == bLightRenders);
	// The scene counts the light as it registers, at commit from within a transaction.
	CHECK(Scene->HasAnyLights() == (bLightRenders && !AutoRTFM::IsClosed()));

	// Added and removed within the transaction: unregistering releases the entity, and the renderer never adds the light.
	UPointLightComponent* const RemovedLight = NewObject<UPointLightComponent>(GetTransientPackage());
	RemovedLight->RegisterComponentWithWorld(World);
	CHECK(RemovedLight->GetStateStreamHandle().IsHandleValid() == (bLightRenders && !AutoRTFM::IsClosed()));
	RemovedLight->UnregisterComponent();
	CHECK(!RemovedLight->GetStateStreamHandle().IsHandleValid());
	CHECK(RemovedLight->SceneProxy == nullptr);

	UE_AUTORTFM_ONCOMMIT(World, Scene, Light, bHasStateStream, bLightRenders)
	{
		// The commit created the light's entity; the one removed within the transaction created and released its own.
		CHECK(Light->GetStateStreamHandle().IsHandleValid() == bLightRenders);

		// The committed light is added, the one removed within the transaction is not.
		if (bHasStateStream)
		{
			UpdateScene(Scene);
			CHECK(World->Scene->HasAnyLights() == bLightRenders);
		}

		Light->UnregisterComponent();
		if (bHasStateStream)
		{
			UpdateScene(Scene);
		}
		CHECK(!World->Scene->HasAnyLights());
		Cleanup(World, Scene);
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
