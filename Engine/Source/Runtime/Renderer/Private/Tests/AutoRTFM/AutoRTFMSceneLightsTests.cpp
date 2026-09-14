// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/TestHarnessAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AutoRTFM/Testing.h"
#include "Components/PointLightComponent.h"
#include "Engine/World.h"
#include "Misc/ScopedCVar.h"
#include "RHI.h"
#include "ScenePrivate.h"
#include "UObject/Package.h"

AUTORTFM_DISABLE static void Cleanup(UWorld* const World, FScene* const Scene)
{
	// This test's add/remove pair leaves no AddedUpdated light commands, so its uploads are
	// no-ops. The asynchronous path still looks up its scatter global shader before learning
	// that; this NullRHI test runner has no global shader map. Keep the synchronous path for
	// both render-thread flushes, so it checks for zero scatters before any shader lookup.
	FScopedCVar<int32> AsyncLightSetupDisabled(TEXT("r.GPUScene.Lights.AsyncSetup"), 0, TEXT("AutoRTFMSceneLightsTests"));

	// AddLight and RemoveLight enqueue render commands. Drain them before releasing the scene,
	// then drain the release command that deletes it. The CVar scope remains active until the
	// render thread has completed both commands, and then restores its prior temporary value.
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

	// `FScene` is explicitly disabled from being created within a transaction, and since it modifies the `UWorld`
	UE_AUTORTFM_OPEN
	{
		World = NewObject<UWorld>(GetTransientPackage());
		World->InitializeNewWorld(UWorld::InitializationValues()
			.InitializeScenes(false)
			.CreateNavigation(false)
			.CreateAISystem(false)
			.ShouldSimulatePhysics(false));

		// Do not use FRendererModule::AllocateScene(): under NullRHI it creates FNullScene, whose
		// light methods are no-ops. Constructing FScene directly exercises the renderer implementation.
		Scene = new FScene(World, /* bInRequiresHitProxies */ false, /* bInIsEditorScene */ false, /* bCreateFXSystem */ false);
	};

	UE_AUTORTFM_ONABORT(World, Scene)
	{
		CHECK(!World->Scene->HasAnyLights());
		Cleanup(World, Scene);
	};

	CHECK(World->Scene == Scene);

	UPointLightComponent* const Light = NewObject<UPointLightComponent>(GetTransientPackage());
	// Prevent registration from adding the light; AddLight below explicitly covers that path.
	Light->bAffectsWorld = false;
	Light->RegisterComponentWithWorld(World);

	CHECK(Light->GetWorld() == World);
	CHECK(Light->SceneProxy == nullptr);
	CHECK(!Scene->HasAnyLights());

	Scene->AddLight(Light);

	CHECK(Scene->HasAnyLights());

	Scene->RemoveLight(Light);

	if (AutoRTFM::IsTransactional())
	{
		CHECK(Scene->HasAnyLights());
	}
	else
	{
		CHECK(!Scene->HasAnyLights());
	}

	UE_AUTORTFM_ONCOMMIT(World, Scene, Light)
	{
		CHECK(!World->Scene->HasAnyLights());
		Light->UnregisterComponent();
		Cleanup(World, Scene);
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
