// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "ScenePrivate.h"
#include "SkyLightRegistration.h"
#include "SkyLightTestUtils.h"
#include "StateStream/SkyLightStateStream.h"
#include "StateStream/StateStreamSceneProxyUtils.h"
#include "Tests/SceneSystemTestUtils.h"

// Several registrations consumed by one scene update: the scene's sky light is the last one registered, and falls back in registration order.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamSerialOrderTest, "StateStream.SerialOrderWithinOneUpdate")
bool FSkyLightStateStreamSerialOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Anchor = TestWorld.SpawnCapturedLight(0);
	USkyLightComponent* B = TestWorld.SpawnCapturedLight(1);
	USkyLightComponent* A = TestWorld.SpawnCapturedLight(0);
	USkyLightComponent* C = TestWorld.SpawnCapturedLight(2);
	for (USkyLightComponent* Light : { A, C })
	{
		Light->SetVisibility(false);
		TestWorld.PumpScene();
	}
	TestTrue(TEXT("A, C hidden: B"), TestWorld.ReadState().ActiveComponent == B);

	// One scene update consumes two registrations and the unregistration between them.
	C->SetVisibility(true);
	TestWorld.EndFrame();
	B->SetVisibility(false);
	TestWorld.EndFrame();
	A->SetVisibility(true);
	TestWorld.EndFrame();
	TestTrue(TEXT("C, A registered: A"), TestWorld.ReadState().ActiveComponent == A);
	TestWorld.DestroyLight(A);
	TestWorld.PumpScene();
	TestTrue(TEXT("A destroyed: C"), TestWorld.ReadState().ActiveComponent == C);
	TestWorld.DestroyLight(C);
	TestWorld.PumpScene();
	TestTrue(TEXT("C destroyed: Anchor"), TestWorld.ReadState().ActiveComponent == Anchor);
	return true;
}

// The blend fraction is only published when it changes: a proxy built by a recreate takes it from the component.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamBlendSurvivesRecreateTest, "StateStream.BlendSurvivesRecreate")
bool FSkyLightStateStreamBlendSurvivesRecreateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(0);
	Light->SetCubemapBlend(LoadGrayCubemap(0), LoadGrayCubemap(2), 0.5f);
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Blended = TestWorld.ReadState();
	TestEqual(TEXT("Blend fraction"), Blended.Light.BlendFraction, 0.5f);

	Light->MarkRenderStateDirty();
	TestWorld.PumpScene();
	const FSkyLightRenderState Recreated = TestWorld.ReadState();
	TestTrue(TEXT("Recreate builds another proxy"), Recreated.ProxyId != Blended.ProxyId);
	TestEqual(TEXT("Blend fraction after the recreate"), Recreated.Light.BlendFraction, 0.5f);
	TestEqual(TEXT("Blended brightness after the recreate"), Recreated.Light.AverageBrightness, Blended.Light.AverageBrightness);
	TestTrue(TEXT("Blended irradiance after the recreate"), IsNearlyEqual(Recreated.Light.IrradianceEnvironmentMap, Blended.Light.IrradianceEnvironmentMap));
	return true;
}

// A setter between a registration and the scene update that consumes it lands on the new proxy, after its first values.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamSetterBeforeFirstUpdateTest, "StateStream.SetterBeforeFirstSceneUpdate")
bool FSkyLightStateStreamSetterBeforeFirstUpdateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(0);
	const uint64 FirstProxy = TestWorld.ReadState().ProxyId;

	Light->MarkRenderStateDirty();
	TestWorld.EndFrame();
	Light->SetIndirectLightingIntensity(7.0f);
	Light->SetVolumetricScatteringIntensity(3.0f);
	const FSkyLightRenderState State = TestWorld.ReadState();
	TestTrue(TEXT("Recreate builds another proxy"), State.ProxyId != FirstProxy);
	TestEqual(TEXT("IndirectLightingIntensity"), State.Light.IndirectLightingIntensity, 7.0f);
	TestEqual(TEXT("VolumetricScatteringIntensity"), State.Light.VolumetricScatteringIntensity, 3.0f);
	return true;
}

// The creation values are clamped, a setter's are not, also when the setter lands in the creation's scene update.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamSetterValuesUnclampedTest, "StateStream.SetterValuesUnclamped")
bool FSkyLightStateStreamSetterValuesUnclampedTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(0);
	Light->SetVolumetricScatteringIntensity(-1.0f);
	Light->SetOcclusionExponent(50.0f);
	Light->SetMinOcclusion(2.0f);
	FSkyLightRenderState State = TestWorld.ReadState();
	TestEqual(TEXT("Setter: VolumetricScatteringIntensity"), State.Light.VolumetricScatteringIntensity, -1.0f);
	// Occlusion setters are not sent to a mobile scene.
	if (TestWorld.GetWorld()->Scene->GetFeatureLevel() > ERHIFeatureLevel::ES3_1)
	{
		TestEqual(TEXT("Setter: OcclusionExponent"), State.Light.OcclusionExponent, 50.0f);
		TestEqual(TEXT("Setter: MinOcclusion"), State.Light.MinOcclusion, 2.0f);
	}

	const uint64 FirstProxy = State.ProxyId;
	Light->MarkRenderStateDirty();
	TestWorld.EndFrame();
	State = TestWorld.ReadState();
	TestTrue(TEXT("Recreate builds another proxy"), State.ProxyId != FirstProxy);
	TestEqual(TEXT("Recreated: VolumetricScatteringIntensity clamped"), State.Light.VolumetricScatteringIntensity, 0.0f);
	TestEqual(TEXT("Recreated: OcclusionExponent clamped"), State.Light.OcclusionExponent, 10.0f);
	TestEqual(TEXT("Recreated: MinOcclusion clamped"), State.Light.MinOcclusion, 1.0f);

	// EndFrame runs no scene update: the recreate and the setter reach the renderer in one window.
	const uint64 SecondProxy = State.ProxyId;
	Light->MarkRenderStateDirty();
	TestWorld.EndFrame();
	Light->SetVolumetricScatteringIntensity(-2.0f);
	State = TestWorld.ReadState();
	TestTrue(TEXT("Setter in the creation's update: recreated"), State.ProxyId != SecondProxy);
	TestEqual(TEXT("Setter in the creation's update: VolumetricScatteringIntensity"), State.Light.VolumetricScatteringIntensity, -2.0f);
	TestEqual(TEXT("Setter in the creation's update: OcclusionExponent still clamped"), State.Light.OcclusionExponent, 10.0f);
	return true;
}

// Registered and unregistered between two scene updates: the proxy never becomes the scene's sky light, and the change is still signalled.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamCreatedAndReleasedTest, "StateStream.CreatedAndReleasedBeforeConsumed")
bool FSkyLightStateStreamCreatedAndReleasedTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Kept = TestWorld.SpawnCapturedLight(0);
	USkyLightComponent* Transient = TestWorld.SpawnCapturedLight(1);
	Transient->SetVisibility(false);
	TestWorld.PumpScene();
	const FSkyLightRenderState Before = TestWorld.ReadState();
	TestTrue(TEXT("Transient hidden: Kept"), Before.ActiveComponent == Kept);
	TestTrue(TEXT("Kept has an entity"), Kept->HasSkyLightStateStreamHandle());
	TestFalse(TEXT("Transient hidden: no entity"), Transient->HasSkyLightStateStreamHandle());

	Transient->SetVisibility(true);
	TestWorld.EndFrame();
	TestTrue(TEXT("Transient shown: entity"), Transient->HasSkyLightStateStreamHandle());
	Transient->SetVisibility(false);
	TestWorld.EndFrame();
	TestFalse(TEXT("Transient hidden again: entity released"), Transient->HasSkyLightStateStreamHandle());
	const FSkyLightRenderState After = TestWorld.ReadState();
	TestTrue(TEXT("Shown and hidden within one update: still Kept"), After.ActiveComponent == Kept);
	TestTrue(TEXT("Same proxy"), After.ProxyId == Before.ProxyId);
#if RHI_RAYTRACING
	TestTrue(TEXT("Path tracer invalidated"), After.PathTracingInvalidationCounter != Before.PathTracingInvalidationCounter);
#endif
	return true;
}

// A specified cubemap capture is plain render commands: no scene render follows it, only the scene update that applies the recreated light.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamCaptureWithoutRenderTest, "StateStream.CubemapCaptureWithoutRender")
bool FSkyLightStateStreamCaptureWithoutRenderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnCubemapLight(LoadGrayCubemap(1));
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState First = TestWorld.ReadState();
	UTEST_TRUE(TEXT("First capture applied by a scene update"), First.HasLight() && First.Texture == Light->GetProcessedSkyTexture());

	Light->SetCubemap(LoadGrayCubemap(0));
	TestWorld.TickCaptures();
	Light->SetCubemap(LoadGrayCubemap(2));
	TestWorld.TickCaptures();
	TestWorld.PumpScene();
	const FSkyLightRenderState Last = TestWorld.ReadState();
	TestTrue(TEXT("Two captures within one scene update: another proxy"), Last.ProxyId != First.ProxyId);
	TestTrue(TEXT("Two captures within one scene update: the last wins"), Last.Light.AverageBrightness > First.Light.AverageBrightness);
	TestTrue(TEXT("The renderer reads the component's current capture"), Last.Texture == Light->GetProcessedSkyTexture());
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamTwoWorldsTest, "StateStream.TwoWorlds")
bool FSkyLightStateStreamTwoWorldsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld WorldA(*this);
	FSkyLightTestWorld WorldB(*this);
	if (!WorldA.IsValid() || !WorldB.IsValid())
	{
		return false;
	}

	USkyLightComponent* LightA = WorldA.SpawnCubemapLight(LoadGrayCubemap(0), EComponentMobility::Stationary);
	USkyLightComponent* LightB = WorldB.SpawnCubemapLight(LoadGrayCubemap(2), EComponentMobility::Stationary);
	WorldA.CaptureAndPump();
	WorldB.CaptureAndPump();
	const FSkyLightRenderState BBefore = WorldB.ReadState();
	UTEST_TRUE(TEXT("Lighting build query of both worlds"), USkyLightComponent::HasSkyLightRequiringLightingBuild(WorldA.GetWorld())
		&& USkyLightComponent::HasSkyLightRequiringLightingBuild(WorldB.GetWorld()));

	LightA->SetIndirectLightingIntensity(3.0f);
	WorldA.PumpScene();
	WorldB.PumpScene();
	const FSkyLightRenderState A = WorldA.ReadState();
	TestTrue(TEXT("Each scene has its own light"), A.ActiveComponent == LightA && WorldB.ReadState().ActiveComponent == LightB);
	TestEqual(TEXT("Writes reach their own world"), A.Light.IndirectLightingIntensity, 3.0f);
	TestSameRenderData(*this, TEXT("Writes do not reach the other world"), WorldB.ReadState(), BBefore);

	WorldA.DestroyLight(LightA);
	WorldA.PumpScene();
	WorldB.PumpScene();
	TestFalse(TEXT("Destroyed in its world"), WorldA.ReadState().HasLight());
	TestFalse(TEXT("HasAnyLights of the emptied world"), WorldA.GetWorld()->Scene->HasAnyLights());
	TestFalse(TEXT("Lighting build query of the emptied world"), USkyLightComponent::HasSkyLightRequiringLightingBuild(WorldA.GetWorld()));
	TestTrue(TEXT("The other world keeps its light"), WorldB.ReadState().ActiveComponent == LightB);
	TestTrue(TEXT("HasAnyLights of the other world"), WorldB.GetWorld()->Scene->HasAnyLights());
	TestTrue(TEXT("Lighting build query of the other world"), USkyLightComponent::HasSkyLightRequiringLightingBuild(WorldB.GetWorld()));
	return true;
}

// The lighting build query uses the mobility each light registered with.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamMobilityChangeTest, "StateStream.LightingBuildQueryFollowsMobility")
bool FSkyLightStateStreamMobilityChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnCubemapLight(LoadGrayCubemap(1), EComponentMobility::Stationary);
	TestWorld.CaptureAndPump();
	UTEST_TRUE(TEXT("Stationary"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));

	Light->SetMobility(EComponentMobility::Movable);
	TestWorld.PumpScene();
	TestTrue(TEXT("Still the sky light"), TestWorld.ReadState().ActiveComponent == Light);
	TestFalse(TEXT("Movable"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));

	Light->SetMobility(EComponentMobility::Stationary);
	TestWorld.PumpScene();
	TestTrue(TEXT("Stationary again"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));

	// The query follows the renderer's sky light, the most recently registered one, not any registered light.
	USkyLightComponent* MovableOnTop = TestWorld.SpawnCubemapLight(LoadGrayCubemap(2));
	TestWorld.CaptureAndPump();
	TestTrue(TEXT("Movable on top is the sky light"), TestWorld.ReadState().ActiveComponent == MovableOnTop);
	TestFalse(TEXT("Movable on top of stationary"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));
	TestWorld.DestroyLight(MovableOnTop);
	TestTrue(TEXT("Stationary uncovered"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));

	TestWorld.DestroyLight(Light);
	TestFalse(TEXT("Destroyed"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));
	return true;
}

// The test world's time never advances: every producer tick closes at the same time.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamEqualTimeTicksTest, "StateStream.EqualTimeTicks")
bool FSkyLightStateStreamEqualTimeTicksTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight();
	for (int32 Index = 1; Index <= 8; ++Index)
	{
		Light->SetIndirectLightingIntensity(float(Index));
		Light->GetOwner()->SetActorLocation(FVector(double(Index), 0.0, 0.0));
		TestWorld.EndFrame();
		// One scene update per producer tick: a consumer one tick late fails here.
		const FSkyLightRenderState State = TestWorld.ReadState();
		TestEqual(FString::Printf(TEXT("Tick %d: intensity"), Index), State.Light.IndirectLightingIntensity, float(Index));
		TestEqual(FString::Printf(TEXT("Tick %d: capture position"), Index), State.Light.CapturePosition, FVector(double(Index), 0.0, 0.0));
	}
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamInterpolatedBetweenTicksTest, "StateStream.InterpolatedBetweenTicks")
bool FSkyLightStateStreamInterpolatedBetweenTicksTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	using namespace UE::Renderer::Tests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}
	UWorld& World = *TestWorld.GetWorld();
	FScene& Scene = *World.Scene->GetRenderScene();

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(0);
	Light->SetCubemapBlend(LoadGrayCubemap(0), LoadGrayCubemap(2), 0.2f);
	TestWorld.CaptureAndPump();
	EndStateStreamTick(World, 1.0);
	const FSkyLightRenderState Older = TestWorld.ReadState();
	UTEST_TRUE(TEXT("The sky light is in the scene"), Older.HasLight());

	Light->SetIntensity(Light->Intensity * 3.0f);
	Light->SetIndirectLightingIntensity(3.0f);
	Light->SetVolumetricScatteringIntensity(3.0f);
	Light->SetCubemapBlend(LoadGrayCubemap(0), LoadGrayCubemap(2), 0.6f);
	const FLinearColor LowerHemisphereColor(0.5f, 0.25f, 0.125f);
	Light->SetLowerHemisphereColor(LowerHemisphereColor);
	Light->GetOwner()->SetActorLocation(FVector(100.0, 0.0, 0.0));
	Light->SetOcclusionContrast(Older.Light.Contrast + 0.4f);
	Light->SetOcclusionExponent(Older.Light.OcclusionExponent + 2.0f);
	Light->SetMinOcclusion(Older.Light.MinOcclusion + 0.5f);
	Light->SetOcclusionTint(FColor::White);
	EndStateStreamTick(World, 2.0);
	RequestStateStreamInterpolationTime(Scene, 1.5);
	const FSkyLightRenderState Halfway = TestWorld.ReadState();
	const FSkyLightRenderState Newer = TestWorld.ReadState();

	// The occlusion component is not written where sky occlusion is unsupported (ES3.1).
	if (Light->IsOcclusionSupported())
	{
		TestEqual(TEXT("Halfway between two ticks the occlusion contrast blends"), Halfway.Light.Contrast, Older.Light.Contrast + 0.2f, 1.e-5f);
		TestEqual(TEXT("Halfway between two ticks the occlusion exponent blends"), Halfway.Light.OcclusionExponent, Older.Light.OcclusionExponent + 1.0f, 1.e-5f);
		TestEqual(TEXT("Halfway between two ticks the min occlusion blends"), Halfway.Light.MinOcclusion, Older.Light.MinOcclusion + 0.25f, 1.e-5f);
		TestEqual(TEXT("At the newer tick the occlusion tint is the tick's"), Newer.Light.OcclusionTint, FLinearColor(FColor::White));
		TestEqual(TEXT("Halfway between two ticks the occlusion tint blends"), Halfway.Light.OcclusionTint.R, 0.5f * (Older.Light.OcclusionTint.R + 1.0f), 1.e-5f);
	}

	UTEST_TRUE(TEXT("The sky light is still in the scene"), Halfway.HasLight() && Newer.HasLight());
	TestTrue(TEXT("No setter recreates the render state"), Halfway.ProxyId == Older.ProxyId);
	TestEqual(TEXT("At the newer tick the color is the tick's"), Newer.EffectiveColor.R, 3.0f * Older.EffectiveColor.R, 1.e-5f);
	TestEqual(TEXT("Halfway between two ticks the color blends"), Halfway.EffectiveColor.R, 2.0f * Older.EffectiveColor.R, 1.e-5f);
	TestEqual(TEXT("Halfway between two ticks the indirect lighting intensity blends"), Halfway.Light.IndirectLightingIntensity, 2.0f, 1.e-5f);
	TestEqual(TEXT("Halfway between two ticks the volumetric scattering intensity blends"), Halfway.Light.VolumetricScatteringIntensity, 2.0f, 1.e-5f);
	TestEqual(TEXT("Halfway between two ticks the cubemap blend fraction blends"), Halfway.Light.BlendFraction, 0.4f, 1.e-5f);
	TestEqual(TEXT("At the newer tick the lower hemisphere color is the tick's"), Newer.Light.LowerHemisphereColor, LowerHemisphereColor);
	TestEqual(TEXT("Halfway between two ticks the lower hemisphere color blends"), Halfway.Light.LowerHemisphereColor, FMath::Lerp(Older.Light.LowerHemisphereColor, LowerHemisphereColor, 0.5f));
	TestEqual(TEXT("The capture position snaps to the newer tick"), Halfway.Light.CapturePosition, FVector(100.0, 0.0, 0.0));
	TestEqual(TEXT("At the newer tick the indirect lighting intensity is the tick's"), Newer.Light.IndirectLightingIntensity, 3.0f);
	TestEqual(TEXT("At the newer tick the cubemap blend fraction is the tick's"), Newer.Light.BlendFraction, 0.6f);
	return true;
}

// Chained blends, A to B then B to C: the captures rewrite the old proxy's textures in place, so a blend from the old fraction would
// fade the new textures backwards.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamCubemapChangeSnapsBlendTest, "StateStream.CubemapChangeSnapsBlend")
bool FSkyLightStateStreamCubemapChangeSnapsBlendTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	using namespace UE::Renderer::Tests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}
	UWorld& World = *TestWorld.GetWorld();
	FScene& Scene = *World.Scene->GetRenderScene();

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(0);
	Light->SetCubemapBlend(LoadGrayCubemap(0), LoadGrayCubemap(1), 1.0f);
	TestWorld.CaptureAndPump();
	EndStateStreamTick(World, 1.0);
	const FSkyLightRenderState Older = TestWorld.ReadState();
	UTEST_TRUE(TEXT("The sky light is in the scene"), Older.HasLight());
	TestEqual(TEXT("The first blend is complete"), Older.Light.BlendFraction, 1.0f);

	Light->SetCubemapBlend(LoadGrayCubemap(1), LoadGrayCubemap(2), 0.0f);
	EndStateStreamTick(World, 2.0);
	RequestStateStreamInterpolationTime(Scene, 1.25);
	const FSkyLightRenderState Early = TestWorld.ReadState();
	RequestStateStreamInterpolationTime(Scene, 1.75);
	const FSkyLightRenderState Late = TestWorld.ReadState();
	UTEST_TRUE(TEXT("The sky light is still in the scene"), Early.HasLight() && Late.HasLight());
	TestTrue(TEXT("The old proxy is still the scene's"), Late.ProxyId == Older.ProxyId);
	TestEqual(TEXT("Early between two ticks a cubemap change shows its fraction as written"), Early.Light.BlendFraction, 0.0f);
	TestEqual(TEXT("Late between two ticks a cubemap change shows its fraction as written"), Late.Light.BlendFraction, 0.0f);

	// The snap ends with its tick.
	Light->SetCubemapBlend(LoadGrayCubemap(1), LoadGrayCubemap(2), 0.5f);
	EndStateStreamTick(World, 3.0);
	RequestStateStreamInterpolationTime(Scene, 2.5);
	TestEqual(TEXT("Without a cubemap change the fraction blends"), TestWorld.ReadState().Light.BlendFraction, 0.25f, 1.e-5f);

	// The cubemap and the fraction change in separate calls of one tick.
	Light->SetCubemapBlend(LoadGrayCubemap(2), LoadGrayCubemap(0), 0.5f);
	Light->SetCubemapBlend(LoadGrayCubemap(2), LoadGrayCubemap(0), 1.0f);
	EndStateStreamTick(World, 4.0);
	RequestStateStreamInterpolationTime(Scene, 3.5);
	TestEqual(TEXT("A fraction written in the tick of a cubemap change shows as written"), TestWorld.ReadState().Light.BlendFraction, 1.0f);

	// Unclamped, the blend from 1 to -1 would reach 0 halfway.
	Light->SetCubemapBlend(LoadGrayCubemap(2), LoadGrayCubemap(0), -1.0f);
	EndStateStreamTick(World, 5.0);
	RequestStateStreamInterpolationTime(Scene, 4.5);
	TestEqual(TEXT("An out of range fraction blends from its rendered value"), TestWorld.ReadState().Light.BlendFraction, 0.5f, 1.e-5f);
	return true;
}

// A light the renderer first consumes while the frame blends toward a cubemap change is built with the fraction as written.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamCreatedDuringSnapTest, "StateStream.CreatedDuringCubemapChangeSnaps")
bool FSkyLightStateStreamCreatedDuringSnapTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	using namespace UE::Renderer::Tests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}
	UWorld& World = *TestWorld.GetWorld();

	// No scene update until both ticks are closed.
	USkyLightComponent* Light = TestWorld.SpawnCubemapLight(LoadGrayCubemap(0));
	Light->SetCubemapBlend(LoadGrayCubemap(0), LoadGrayCubemap(1), 1.0f);
	TestWorld.TickCaptures();
	EndStateStreamTick(World, 1.0);
	Light->SetCubemapBlend(LoadGrayCubemap(1), LoadGrayCubemap(2), 0.0f);
	EndStateStreamTick(World, 2.0);
	RequestStateStreamInterpolationTime(*World.Scene->GetRenderScene(), 1.5);
	const FSkyLightRenderState Halfway = TestWorld.ReadState();
	UTEST_TRUE(TEXT("The sky light is in the scene"), Halfway.HasLight());
	TestEqual(TEXT("The first proxy shows the fraction of the cubemap change as written"), Halfway.Light.BlendFraction, 0.0f);
	return true;
}

// The world and its scene go away with a consumed light, unconsumed writes, and a light the scene never consumed.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamWorldTeardownTest, "StateStream.WorldTeardownWithLiveLights")
bool FSkyLightStateStreamWorldTeardownTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	const UWorld* TornDownWorld = nullptr;
	{
		FSkyLightTestWorld TestWorld(*this);
		if (!TestWorld.IsValid())
		{
			return false;
		}
		TornDownWorld = TestWorld.GetWorld();
		USkyLightComponent* Light = TestWorld.SpawnCapturedLight();
		Light->SetCubemapBlend(LoadGrayCubemap(1), LoadGrayCubemap(2), 0.5f);
		TestWorld.CaptureAndPump();
		Light->SetIntensity(4.0f);
		Light->SetCubemapBlend(LoadGrayCubemap(1), LoadGrayCubemap(2), 0.25f);
		// Captured, so it has an entity; no scene update follows.
		TestWorld.SpawnCubemapLight(LoadGrayCubemap(0), EComponentMobility::Stationary);
		TestWorld.TickCaptures();
		UTEST_TRUE(TEXT("Lighting build entry while the world lives"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TornDownWorld));
		TestEqual(TEXT("Both lights are recorded while the world lives"), UE::SkyLight::Private::GetNumRegisteredSkyLights(TornDownWorld), 2);
	}
	FlushRenderingCommands();
	TestFalse(TEXT("No lighting build entry outlives the world"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TornDownWorld));
	// A movable light's record never shows in the query: a later world at the same address would inherit it.
	TestEqual(TEXT("No sky light record outlives the world"), UE::SkyLight::Private::GetNumRegisteredSkyLights(TornDownWorld), 0);
	return true;
}

namespace UE::Renderer::Private::SkyLightTests
{
	struct FCountedProxy
	{
		FCountedProxy() { ++NumAlive; }
		~FCountedProxy() { --NumAlive; }
		static inline int32 NumAlive = 0;
	};

	struct FCountedProxyComponent
	{
		FCountedProxy* SceneProxy = nullptr;
	};
}

#if WITH_EDITOR
// PIE purges the editor world's scene: it keeps a scene with no renderer, so no sky light entity exists until the scene is restored.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStateStreamPurgedSceneTest, "StateStream.PurgedScene")
bool FSkyLightStateStreamPurgedSceneTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	CVars.Set(TEXT("r.PurgeEditorSceneDuringPIE"), 1);
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}
	UWorld* World = TestWorld.GetWorld();

	USkyLightComponent* Light = TestWorld.SpawnCubemapLight(LoadGrayCubemap(1), EComponentMobility::Stationary);
	TestWorld.CaptureAndPump();
	UTEST_TRUE(TEXT("Before the purge: the sky light"), TestWorld.ReadState().ActiveComponent == Light);
	TestEqual(TEXT("Before the purge: recorded"), UE::SkyLight::Private::GetNumRegisteredSkyLights(World), 1);

	// Re-registers every component against the purged scene.
	TestWorld.PurgeScene();
	UTEST_TRUE(TEXT("Purged: a scene without a renderer"), World->Scene && !World->Scene->GetRenderScene());
	TestEqual(TEXT("Purged: not recorded"), UE::SkyLight::Private::GetNumRegisteredSkyLights(World), 0);
	TestFalse(TEXT("Purged: no lighting build dependency"), USkyLightComponent::HasSkyLightRequiringLightingBuild(World));

	// The helper the proxy producers create through: a world whose scene has no renderer has no game producer, so no proxy is built.
	const int32 NumAliveBefore = FCountedProxy::NumAlive;
	UE::StateStream::TStateStreamHandle<UE::StateStream::SkyLight::FEntity> Handle;
	TestNull(TEXT("Purged: no game producer"), UE::StateStream::GetGameProducer(World));
	bool bBuilt = false;
	FCountedProxy* Proxy = UE::StateStream::BuildSceneProxy<FCountedProxyComponent>(World, Handle,
		UE::StateStream::SkyLight::FEntity{ .Serial = 1 }, [&bBuilt]() { bBuilt = true; return new FCountedProxy(); }, 0, UE::StateStream::EEntityMobility::Static);
	TestNull(TEXT("Purged: no proxy is returned"), Proxy);
	TestFalse(TEXT("Purged: no proxy is built"), bBuilt);
	TestEqual(TEXT("Purged: no proxy is alive"), FCountedProxy::NumAlive, NumAliveBefore);
	TestEqual(TEXT("Purged: no entity is created"), Handle.GetHandleId(), 0u);

	Light->SetIndirectLightingIntensity(3.0f);
	Light->SetCubemapBlend(LoadGrayCubemap(1), LoadGrayCubemap(2), 0.5f);
	Light->GetOwner()->SetActorLocation(FVector(100.0, 0.0, 0.0));
	Light->RecaptureSky();
	USkyLightComponent::UpdateSkyCaptureContents(World);
	TestWorld.EndFrame();
	TestEqual(TEXT("Purged, after setters and a capture tick: not recorded"), UE::SkyLight::Private::GetNumRegisteredSkyLights(World), 0);

	TestWorld.RestoreScene();
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Restored = TestWorld.ReadState();
	TestTrue(TEXT("Restored: the sky light"), Restored.ActiveComponent == Light);
	TestEqual(TEXT("Restored: the value set while purged"), Restored.Light.IndirectLightingIntensity, 3.0f);
	TestEqual(TEXT("Restored: recorded once"), UE::SkyLight::Private::GetNumRegisteredSkyLights(World), 1);
	TestTrue(TEXT("Restored: lighting build dependency"), USkyLightComponent::HasSkyLightRequiringLightingBuild(World));
	return true;
}
#endif // WITH_EDITOR

// A stationary sky light capturing the scene: the path a lighting build depends on.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStationaryCapturedSceneTest, "Capture.StationaryCapturedScene")
bool FSkyLightStationaryCapturedSceneTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnLight([](USkyLightComponent& Component)
		{
			Component.SetMobility(EComponentMobility::Stationary);
			Component.SourceType = SLS_CapturedScene;
			Component.CubemapResolution = 32;
		});
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Captured = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Captured: light is active"), Captured.ActiveComponent == Light);
	TestFalse(TEXT("Captured: proxy is not movable"), Captured.bMovable);
	TestEqual(TEXT("Captured: texture size"), Captured.TextureSize, 32u);
	TestTrue(TEXT("Captured: renderer texture is the component's"), Captured.Texture != nullptr && Captured.Texture == Light->GetProcessedSkyTexture());
	TestTrue(TEXT("Captured: requires a lighting build"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));

	Light->SetIndirectLightingIntensity(3.0f);
	TestWorld.PumpScene();
	TestEqual(TEXT("Setter after the capture"), TestWorld.ReadState().Light.IndirectLightingIntensity, 3.0f);

	// A recapture at the same resolution writes the result the proxy already shares.
	Light->RecaptureSky();
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Recaptured = TestWorld.ReadState();
	TestTrue(TEXT("Recaptured: light is active"), Recaptured.ActiveComponent == Light);
	TestTrue(TEXT("Recaptured: same texture"), Recaptured.Texture == Captured.Texture);
	TestEqual(TEXT("Recaptured: setter value kept"), Recaptured.Light.IndirectLightingIntensity, 3.0f);
	TestTrue(TEXT("Recaptured: still requires a lighting build"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));
	return true;
}

// The atmosphere reads the lighting build query as it registers: without build data it counts as unbuilt lighting only while a sky light is not movable.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightAtmosphereLightingBuildTest, "StaticLighting.AtmosphereFollowsSkyLightMobility")
bool FSkyLightAtmosphereLightingBuildTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	const FScene* Scene = TestWorld.GetWorld()->Scene->GetRenderScene();
	// The scene adds and removes the atmosphere at its next update.
	auto ReadNumUnbuilt = [Scene, &TestWorld]()
	{
		TestWorld.UpdateScene();
		return int32(Scene->NumUncachedStaticLightingInteractions);
	};
	auto ReregisterAtmosphere = [&TestWorld]()
	{
		for (TActorIterator<ASkyAtmosphere> It(TestWorld.GetWorld()); It; ++It)
		{
			It->GetComponent()->MarkRenderStateDirty();
		}
		TestWorld.EndFrame();
	};

	// The sun is movable, so only the sky light can make the atmosphere depend on a build.
	USkyLightComponent* Light = TestWorld.SpawnCubemapLight(LoadGrayCubemap(1), EComponentMobility::Stationary);
	TestWorld.CaptureAndPump();
	const int32 NumUnbuiltWithoutAtmosphere = ReadNumUnbuilt();
	TestWorld.SpawnSky();
	TestWorld.EndFrame();
	TestEqual(TEXT("Stationary sky light: atmosphere is unbuilt"), ReadNumUnbuilt(), NumUnbuiltWithoutAtmosphere + 1);

	Light->SetMobility(EComponentMobility::Movable);
	TestWorld.EndFrame();
	ReregisterAtmosphere();
	TestEqual(TEXT("Movable sky light: nothing to build"), ReadNumUnbuilt(), NumUnbuiltWithoutAtmosphere);

	// Read on the game thread as the sky light registers: no scene update between the mobility change and the atmosphere.
	Light->SetMobility(EComponentMobility::Stationary);
	TestWorld.EndFrame();
	ReregisterAtmosphere();
	TestEqual(TEXT("Stationary again: atmosphere is unbuilt"), ReadNumUnbuilt(), NumUnbuiltWithoutAtmosphere + 1);

	TestWorld.DestroyLight(Light);
	ReregisterAtmosphere();
	TestEqual(TEXT("No sky light: nothing to build"), ReadNumUnbuilt(), NumUnbuiltWithoutAtmosphere);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
