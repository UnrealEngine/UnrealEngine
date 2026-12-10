// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/SkyLightComponent.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "ReflectionEnvironmentSceneExtension.h"
#include "RenderingThread.h"
#include "SceneProxies/SkyLightSceneProxy.h"
#include "ScenePrivate.h"
#include "SceneUniformBuffer.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkyLightNoRendererSceneUniformFillTest, "System.Renderer.SceneExtensions.SkyLightNoRendererSceneUniformFill", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FSkyLightNoRendererSceneUniformFillTest::RunTest(const FString& Parameters)
{
	constexpr bool bInformEngineOfWorld = false;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, bInformEngineOfWorld, TEXT("SkyLightNoRendererSceneUniformFillTest"));
	FScene* Scene = World && World->Scene ? World->Scene->GetRenderScene() : nullptr;
	if (TestNotNull(TEXT("The test world has a renderer scene"), Scene))
	{
		USkyLightComponent* SkyLightComponent = NewObject<USkyLightComponent>(World);
		SkyLightComponent->VolumetricScatteringIntensity = 2.5f;
		FSkyLightSceneProxy* SkyLightProxy = new FSkyLightSceneProxy(SkyLightComponent);

		FSkyLightSceneParameters Expected;
		Expected.ApplyPrecomputedBentNormalShadowingFlag = SkyLightProxy->bCastShadows && SkyLightProxy->bWantsStaticShadowing ? 1.0f : 0.0f;
		Expected.AffectReflectionFlag = SkyLightProxy->bAffectReflection ? 1.0f : 0.0f;
		Expected.AffectGlobalIlluminationFlag = SkyLightProxy->bAffectGlobalIllumination ? 1.0f : 0.0f;
		Expected.VolumetricScatteringIntensity = SkyLightProxy->VolumetricScatteringIntensity;

		FSkyLightSceneParameters Bound;
		ENQUEUE_RENDER_COMMAND(SkyLightNoRendererSceneUniformFill)(
			[Scene, SkyLightProxy, &Bound](FRHICommandListImmediate&)
		{
			FReflectionEnvironmentSceneExtension& ReflectionExtension = Scene->GetExtension<FReflectionEnvironmentSceneExtension>();
			FSkyLightSceneProxy* SavedSkyLight = ReflectionExtension.SkyLight;
			ReflectionExtension.SkyLight = SkyLightProxy;

			FSkyLightSceneParameters Sentinel;
			Sentinel.ApplyPrecomputedBentNormalShadowingFlag = -1.0f;
			Sentinel.AffectReflectionFlag = -1.0f;
			Sentinel.AffectGlobalIlluminationFlag = -1.0f;
			Sentinel.VolumetricScatteringIntensity = -1.0f;
			FSceneUniformBuffer SceneUniforms;
			SceneUniforms.Set(SceneUB::SkyLight, Sentinel);
			FScene::SetSceneUniformsNoRenderer(Scene, SceneUniforms);
			Bound = SceneUniforms.Get(SceneUB::SkyLight);

			ReflectionExtension.SkyLight = SavedSkyLight;
			delete SkyLightProxy;
		});
		FlushRenderingCommands();

		TestTrue(TEXT("The intensity under test is not the default"), Expected.VolumetricScatteringIntensity != 0.0f);
		TestEqual(TEXT("No-renderer fill: VolumetricScatteringIntensity"), Bound.VolumetricScatteringIntensity, Expected.VolumetricScatteringIntensity);
		TestEqual(TEXT("No-renderer fill: AffectReflectionFlag"), Bound.AffectReflectionFlag, Expected.AffectReflectionFlag);
		TestEqual(TEXT("No-renderer fill: AffectGlobalIlluminationFlag"), Bound.AffectGlobalIlluminationFlag, Expected.AffectGlobalIlluminationFlag);
		TestEqual(TEXT("No-renderer fill: ApplyPrecomputedBentNormalShadowingFlag"), Bound.ApplyPrecomputedBentNormalShadowingFlag, Expected.ApplyPrecomputedBentNormalShadowingFlag);

		SkyLightComponent->DestroyComponent();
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
