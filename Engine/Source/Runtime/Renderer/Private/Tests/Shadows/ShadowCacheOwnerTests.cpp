// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "ScenePrivate.h"
#include "ShadowRendering.h"
#include "Shadows/ShadowSceneExtension.h"
#include "Tests/Shadows/ShadowTestScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShadowCachePreshadowWorldOffsetTest,
	"System.Renderer.Shadow.Cache.PreshadowWorldOffset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FShadowCachePreshadowWorldOffsetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow::Test;

	FShadowTestScene TestScene;
	if (!TestTrue(TEXT("Engine cube is available"), TestScene.IsValid()))
	{
		return false;
	}

	FScene* Scene = &TestScene.GetScene();
	FShadowSceneExtension& ShadowSceneExtension = Scene->GetExtension<FShadowSceneExtension>();

	TRefCountPtr<FProjectedShadowInfo> Preshadow = new FProjectedShadowInfo();
	Preshadow->PreShadowTranslation = FVector(10.0, 20.0, 30.0);
	Preshadow->ShadowBounds = FSphere(FVector(100.0, 200.0, 300.0), 50.0);
	ENQUEUE_RENDER_COMMAND(AddCachedPreshadow)([&ShadowSceneExtension, Preshadow](FRHICommandListImmediate&)
	{
		ShadowSceneExtension.CachedPreshadows.Add(Preshadow);
	});

	const FVector Offset(1000.0, -2000.0, 500.0);
	Scene->ApplyWorldOffset(Offset);
	FlushRenderingCommands();

	TestEqual(TEXT("Preshadow translation moves against the offset"), FVector(Preshadow->PreShadowTranslation), FVector(10.0, 20.0, 30.0) - Offset);
	TestEqual(TEXT("Preshadow bounds move with the offset"), FVector(Preshadow->ShadowBounds.Center), FVector(100.0, 200.0, 300.0) + Offset);

	ENQUEUE_RENDER_COMMAND(ResetCachedPreshadows)([&ShadowSceneExtension](FRHICommandListImmediate&)
	{
		ShadowSceneExtension.CachedPreshadows.Reset();
	});
	FlushRenderingCommands();

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShadowCachePreshadowLightRemovalTest,
	"System.Renderer.Shadow.Cache.PreshadowLightRemoval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FShadowCachePreshadowLightRemovalTest::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow::Test;

	FShadowTestScene TestScene;
	if (!TestTrue(TEXT("Engine cube is available"), TestScene.IsValid()))
	{
		return false;
	}

	UStaticMeshComponent* Caster = TestScene.AddPrimitive(FTransform::Identity, EComponentMobility::Movable);
	UPointLightComponent* Light = TestScene.AddLight<UPointLightComponent>(FTransform(FVector(0.0, 0.0, 300.0)), EComponentMobility::Stationary, [](UPointLightComponent& Component)
	{
		Component.SetAttenuationRadius(1000.0f);
	});
	TestScene.Flush();

	FLightSceneInfo* LightSceneInfo = TestScene.FindLightSceneInfo(*Light);
	const FPrimitiveSceneInfo* CasterSceneInfo = TestScene.FindPrimitiveSceneInfo(*Caster);
	if (!TestNotNull(TEXT("Light is in the scene"), LightSceneInfo) || !TestNotNull(TEXT("Caster is in the scene"), CasterSceneInfo))
	{
		return false;
	}

	FPerObjectProjectedShadowInitializer Initializer;
	Initializer.PreShadowTranslation = FVector::ZeroVector;
	Initializer.WorldToLight = FMatrix::Identity;
	Initializer.Scales = FVector2D(1.0, 1.0);
	Initializer.SubjectBounds = CasterSceneInfo->Proxy->GetBounds();
	Initializer.WAxis = FVector4(0.0, 0.0, 0.0, 1.0);
	Initializer.MinLightW = 0.1f;
	Initializer.MaxDistanceToCastInLightW = 1000.0f;

	FShadowSceneExtension& ShadowSceneExtension = TestScene.GetScene().GetExtension<FShadowSceneExtension>();
	TRefCountPtr<FProjectedShadowInfo> Preshadow = new FProjectedShadowInfo();
	bool bIsSetUp = false;
	bool bAddedToLayout = false;
	uint32 ElementSizeX = 0;
	uint32 ElementSizeY = 0;
	ENQUEUE_RENDER_COMMAND(AddCachedPreshadow)([&](FRHICommandListImmediate&)
	{
		const bool bPreShadow = true;
		const bool bTranslucentShadow = false;
		bIsSetUp = Preshadow->SetupPerObjectProjection(LightSceneInfo, CasterSceneInfo, Initializer, bPreShadow, 64, 64, 4, 1.0f, bTranslucentShadow);
		if (!bIsSetUp)
		{
			return;
		}

		ElementSizeX = Preshadow->ResolutionX + Preshadow->BorderSize * 2;
		ElementSizeY = Preshadow->ResolutionY + Preshadow->BorderSize * 2;
		ShadowSceneExtension.PreshadowCacheLayout = FTextureLayout(1, 1, ElementSizeX, ElementSizeY);
		bAddedToLayout = ShadowSceneExtension.PreshadowCacheLayout.AddElement(Preshadow->X, Preshadow->Y, ElementSizeX, ElementSizeY);
		ShadowSceneExtension.CachedPreshadows.Add(Preshadow);
	});
	FlushRenderingCommands();

	if (!TestTrue(TEXT("Preshadow projection is set up"), bIsSetUp))
	{
		return false;
	}

	TestTrue(TEXT("Preshadow fills the layout"), bAddedToLayout);

	Light->UnregisterComponent();
	TestScene.Flush();

	TestEqual(TEXT("Removing the light releases its cached preshadow"), ShadowSceneExtension.CachedPreshadows.Num(), 0);

	bool bIsRectangleFreed = false;
	ENQUEUE_RENDER_COMMAND(ResetCachedPreshadows)([&ShadowSceneExtension, ElementSizeX, ElementSizeY, &bIsRectangleFreed](FRHICommandListImmediate&)
	{
		uint32 FreedX = 0;
		uint32 FreedY = 0;
		bIsRectangleFreed = ShadowSceneExtension.PreshadowCacheLayout.AddElement(FreedX, FreedY, ElementSizeX, ElementSizeY);
		ShadowSceneExtension.CachedPreshadows.Reset();
		ShadowSceneExtension.PreshadowCacheLayout = FTextureLayout(0, 0, 0, 0);
	});
	FlushRenderingCommands();

	TestTrue(TEXT("Removing the light frees the preshadow's layout rectangle"), bIsRectangleFreed);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
