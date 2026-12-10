// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/World.h"
#include "HairStrands/HairStrandsSceneExtension.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "ScenePrivate.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHairTransientResourcesOwnedTest, "System.Renderer.SceneExtensions.HairTransientResourcesOwned", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FHairTransientResourcesOwnedTest::RunTest(const FString& Parameters)
{
	constexpr bool bInformEngineOfWorld = false;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, bInformEngineOfWorld, TEXT("HairTransientResourcesOwnedTest"));
	FScene* Scene = World && World->Scene ? World->Scene->GetRenderScene() : nullptr;
	if (TestNotNull(TEXT("The test world has a renderer scene"), Scene))
	{
		FHairStrandsSceneExtension& HairStrandsExtension = Scene->GetExtension<FHairStrandsSceneExtension>();
		FHairTransientResources* FirstResources = nullptr;
		FHairTransientResources* SecondResources = nullptr;
		ENQUEUE_RENDER_COMMAND(AllocateHairTransientResourcesTest)(
			[&HairStrandsExtension, &FirstResources, &SecondResources](FRHICommandListImmediate& RHICmdList)
		{
			const FVector PreViewTranslation = FVector::ZeroVector;

			FRDGBuilder FirstGraphBuilder(RHICmdList);
			FirstResources = HairStrandsExtension.AllocateTransientResources(FirstGraphBuilder, PreViewTranslation);
			FirstGraphBuilder.Execute();

			FRDGBuilder SecondGraphBuilder(RHICmdList);
			SecondResources = HairStrandsExtension.AllocateTransientResources(SecondGraphBuilder, PreViewTranslation);
			SecondGraphBuilder.Execute();
		});
		FlushRenderingCommands();

		TestTrue(TEXT("The scene's hair extension owns the transient resources"), FirstResources != nullptr && HairStrandsExtension.GetTransientResources() == FirstResources);
		TestTrue(TEXT("Allocating again reuses the extension's transient resources"), SecondResources == FirstResources);
	}

	if (World)
	{
		World->DestroyWorld(bInformEngineOfWorld);
		if (World->Scene)
		{
			World->Scene->Release();
			World->Scene = nullptr;
		}

		FlushRenderingCommands();
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING