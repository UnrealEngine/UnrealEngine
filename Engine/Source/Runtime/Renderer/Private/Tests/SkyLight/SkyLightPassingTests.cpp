// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SkyLightComponent.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SkyLightTestUtils.h"

IMPLEMENT_SKYLIGHT_TEST(FSkyLightPassingAllPropertiesTest, "Passing.AllProperties")
bool FSkyLightPassingAllPropertiesTest::RunTest(const FString& Parameters)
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

	const FVector Location(10.0, 20.0, 30.0);
	USkyLightComponent* Light = TestWorld.SpawnLight([Location](USkyLightComponent& Component)
		{
			Component.SetMobility(EComponentMobility::Stationary);
			Component.SourceType = SLS_SpecifiedCubemap;
			Component.Cubemap = LoadGrayCubemap(1);
			Component.CubemapResolution = 64;
			Component.Intensity = 2.0f;
			Component.LightColor = FColor(64, 128, 255);
			Component.IndirectLightingIntensity = 3.0f;
			Component.VolumetricScatteringIntensity = -1.0f;
			Component.SkyDistanceThreshold = 1.0f;
			Component.OcclusionMaxDistance = 777.0f;
			Component.Contrast = 0.5f;
			Component.OcclusionExponent = 20.0f;
			Component.MinOcclusion = 2.0f;
			Component.OcclusionTint = FColor(10, 20, 30);
			Component.OcclusionCombineMode = OCM_Multiply;
			Component.bLowerHemisphereIsBlack = false;
			Component.LowerHemisphereColor = FLinearColor(0.1f, 0.2f, 0.3f);
			Component.CastShadows = false;
			Component.bCastVolumetricShadow = false;
			Component.CastRaytracedShadow = ECastRayTracedShadow::Disabled;
			Component.bAffectReflection = false;
			Component.bAffectGlobalIllumination = false;
			Component.bTransmission = true;
			Component.bCloudAmbientOcclusion = true;
			Component.CloudAmbientOcclusionExtent = 11.0f;
			Component.CloudAmbientOcclusionStrength = 0.25f;
			Component.CloudAmbientOcclusionMapResolutionScale = 2.0f;
			Component.CloudAmbientOcclusionApertureScale = 0.5f;
			Component.GetOwner()->SetActorLocation(Location);
		});
	TestWorld.CaptureAndPump();

	const FSkyLightRenderState State = TestWorld.ReadState();
	if (!TestTrue(TEXT("Light is active"), State.HasLight()))
	{
		return false;
	}
	const FSkyLightSnapshot& Snapshot = State.Light;
	TestTrue(TEXT("Active component"), State.ActiveComponent == Light);
	TestFalse(TEXT("SpecifiedCubemapColorScale is set"), Snapshot.SpecifiedCubemapColorScale.IsAlmostBlack());
	TestEqual(TEXT("EffectiveColor"), State.EffectiveColor, FLinearColor(FColor(64, 128, 255)) * 2.0f * Snapshot.SpecifiedCubemapColorScale);
	TestEqual(TEXT("IndirectLightingIntensity"), Snapshot.IndirectLightingIntensity, 3.0f);
	TestEqual(TEXT("VolumetricScatteringIntensity clamped at create"), Snapshot.VolumetricScatteringIntensity, 0.0f);
	TestEqual(TEXT("SkyDistanceThreshold clamped at create"), Snapshot.SkyDistanceThreshold, 5.0f);
	TestEqual(TEXT("OcclusionMaxDistance"), Snapshot.OcclusionMaxDistance, 777.0f);
	TestEqual(TEXT("Contrast"), Snapshot.Contrast, 0.5f);
	TestEqual(TEXT("OcclusionExponent clamped at create"), Snapshot.OcclusionExponent, 10.0f);
	TestEqual(TEXT("MinOcclusion clamped at create"), Snapshot.MinOcclusion, 1.0f);
	TestEqual(TEXT("OcclusionTint"), Snapshot.OcclusionTint, FLinearColor(FColor(10, 20, 30)));
	TestEqual(TEXT("OcclusionCombineMode"), Snapshot.OcclusionCombineMode, int32(OCM_Multiply));
	TestFalse(TEXT("bLowerHemisphereIsSolidColor"), Snapshot.bLowerHemisphereIsSolidColor);
	TestEqual(TEXT("LowerHemisphereColor"), Snapshot.LowerHemisphereColor, FLinearColor(0.1f, 0.2f, 0.3f));
	TestFalse(TEXT("bCastShadows"), bool(Snapshot.bCastShadows));
	TestFalse(TEXT("bCastVolumetricShadow"), bool(Snapshot.bCastVolumetricShadow));
	TestEqual(TEXT("CastRayTracedShadow"), Snapshot.CastRayTracedShadow, int32(ECastRayTracedShadow::Disabled));
	TestFalse(TEXT("bAffectReflection"), bool(Snapshot.bAffectReflection));
	TestFalse(TEXT("bAffectGlobalIllumination"), bool(Snapshot.bAffectGlobalIllumination));
	TestTrue(TEXT("bTransmission"), bool(Snapshot.bTransmission));
	TestTrue(TEXT("bCloudAmbientOcclusion"), Snapshot.bCloudAmbientOcclusion);
	TestEqual(TEXT("CloudAmbientOcclusionExtent"), Snapshot.CloudAmbientOcclusionExtent, 11.0f);
	TestEqual(TEXT("CloudAmbientOcclusionStrength"), Snapshot.CloudAmbientOcclusionStrength, 0.25f);
	TestEqual(TEXT("CloudAmbientOcclusionMapResolutionScale"), Snapshot.CloudAmbientOcclusionMapResolutionScale, 2.0f);
	TestEqual(TEXT("CloudAmbientOcclusionApertureScale"), Snapshot.CloudAmbientOcclusionApertureScale, 0.5f);
	TestFalse(TEXT("bRealTimeCaptureEnabled"), Snapshot.bRealTimeCaptureEnabled);
	TestEqual(TEXT("CapturePosition"), Snapshot.CapturePosition, Location);
	TestEqual(TEXT("CaptureCubeMapResolution"), Snapshot.CaptureCubeMapResolution, 64u);
	TestEqual(TEXT("BlendFraction"), Snapshot.BlendFraction, 0.0f);
	TestTrue(TEXT("Stationary: bWantsStaticShadowing"), bool(Snapshot.bWantsStaticShadowing));
	TestFalse(TEXT("Stationary: movable"), State.bMovable);
	TestEqual(TEXT("bHasStaticLighting"), bool(Snapshot.bHasStaticLighting), Light->HasStaticLighting());

	Light->SetMobility(EComponentMobility::Movable);
	TestWorld.PumpScene();
	const FSkyLightRenderState MovableState = TestWorld.ReadState();
	if (TestTrue(TEXT("Movable light is active"), MovableState.HasLight()))
	{
		TestFalse(TEXT("Movable: bWantsStaticShadowing"), bool(MovableState.Light.bWantsStaticShadowing));
		TestTrue(TEXT("Movable: movable"), MovableState.bMovable);
		TestFalse(TEXT("Movable: bHasStaticLighting"), bool(MovableState.Light.bHasStaticLighting));
	}
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightPassingGatesTest, "Passing.Gates")
bool FSkyLightPassingGatesTest::RunTest(const FString& Parameters)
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
	TestWorld.PumpScene();
	TestFalse(TEXT("No processed texture yet: no light"), TestWorld.ReadState().HasLight());

	TestWorld.CaptureAndPump();
	TestTrue(TEXT("Captured: light"), TestWorld.ReadState().HasLight());

	Light->SetVisibility(false);
	TestWorld.PumpScene();
	TestFalse(TEXT("Hidden: no light"), TestWorld.ReadState().HasLight());

	Light->SetVisibility(true);
	TestWorld.PumpScene();
	TestTrue(TEXT("Shown: light"), TestWorld.ReadState().HasLight());

	Light->bAffectsWorld = false;
	Light->MarkRenderStateDirty();
	TestWorld.PumpScene();
	TestFalse(TEXT("bAffectsWorld false: no light"), TestWorld.ReadState().HasLight());

	Light->bAffectsWorld = true;
	Light->Cubemap = nullptr;
	Light->MarkRenderStateDirty();
	TestWorld.PumpScene();
	TestFalse(TEXT("Null cubemap: no light"), TestWorld.ReadState().HasLight());

	// A real time light needs neither a cubemap nor a processed texture.
	Light->SetRealTimeCaptureEnabled(true);
	TestWorld.PumpScene();
	const FSkyLightRenderState RealTimeState = TestWorld.ReadState();
	if (TestTrue(TEXT("Real time: light"), RealTimeState.HasLight()))
	{
		TestTrue(TEXT("Real time flag"), RealTimeState.Light.bRealTimeCaptureEnabled);
	}
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightPassingRecreateTest, "Passing.RecreateAtEndOfFrame")
bool FSkyLightPassingRecreateTest::RunTest(const FString& Parameters)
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
	Light->OcclusionMaxDistance = 123.0f;
	Light->MarkRenderStateDirty();
	FlushRenderingCommands();
	TestEqual(TEXT("Before end of frame: old value"), TestWorld.ReadState().Light.OcclusionMaxDistance, 1000.0f);
	TestWorld.PumpScene();
	TestEqual(TEXT("After end of frame: new value"), TestWorld.ReadState().Light.OcclusionMaxDistance, 123.0f);
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightUpdateSettersTest, "Update.Setters")
bool FSkyLightUpdateSettersTest::RunTest(const FString& Parameters)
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
	const FSkyLightRenderState Before = TestWorld.ReadState();

	Light->SetIntensity(3.0f);
	Light->SetLightColor(FLinearColor(FColor(255, 0, 0)));
	Light->SetIndirectLightingIntensity(4.0f);
	Light->SetVolumetricScatteringIntensity(-2.0f);
	Light->SetLowerHemisphereColor(FLinearColor(0.5f, 0.25f, 0.125f));
	TestWorld.PumpScene();
	const FSkyLightRenderState AfterColor = TestWorld.ReadState();
	TestEqual(TEXT("EffectiveColor"), AfterColor.EffectiveColor, FLinearColor(FColor(255, 0, 0)) * 3.0f * AfterColor.Light.SpecifiedCubemapColorScale);
	TestEqual(TEXT("IndirectLightingIntensity"), AfterColor.Light.IndirectLightingIntensity, 4.0f);
	// The fast path skips the create-time clamp.
	TestEqual(TEXT("VolumetricScatteringIntensity not clamped on update"), AfterColor.Light.VolumetricScatteringIntensity, -2.0f);
	TestEqual(TEXT("LowerHemisphereColor"), AfterColor.Light.LowerHemisphereColor, FLinearColor(0.5f, 0.25f, 0.125f));

	Light->SetOcclusionTint(FColor(1, 2, 3));
	Light->SetOcclusionContrast(0.75f);
	Light->SetOcclusionExponent(20.0f);
	Light->SetMinOcclusion(2.0f);
	TestWorld.PumpScene();
	const FSkyLightRenderState AfterOcclusion = TestWorld.ReadState();
	// Occlusion setters are not sent to a mobile scene.
	if (TestWorld.GetWorld()->Scene->GetFeatureLevel() > ERHIFeatureLevel::ES3_1)
	{
		TestEqual(TEXT("OcclusionTint"), AfterOcclusion.Light.OcclusionTint, FLinearColor(FColor(1, 2, 3)));
		TestEqual(TEXT("Contrast"), AfterOcclusion.Light.Contrast, 0.75f);
		TestEqual(TEXT("OcclusionExponent not clamped on update"), AfterOcclusion.Light.OcclusionExponent, 20.0f);
		TestEqual(TEXT("MinOcclusion not clamped on update"), AfterOcclusion.Light.MinOcclusion, 2.0f);
	}

	const FVector Location(100.0, 200.0, 300.0);
	Light->GetOwner()->SetActorLocation(Location);
	FlushRenderingCommands();
	TestEqual(TEXT("Move before end of frame: old position"), TestWorld.ReadState().Light.CapturePosition, FVector::ZeroVector);
	TestWorld.PumpScene();
	const FSkyLightRenderState AfterMove = TestWorld.ReadState();
	TestEqual(TEXT("Move after end of frame"), AfterMove.Light.CapturePosition, Location);

	TestTrue(TEXT("No re-create"), AfterMove.ProxyId == Before.ProxyId);
	TestEqual(TEXT("OcclusionMaxDistance untouched"), AfterMove.Light.OcclusionMaxDistance, Before.Light.OcclusionMaxDistance);
	TestEqual(TEXT("AverageBrightness untouched"), AfterMove.Light.AverageBrightness, Before.Light.AverageBrightness);
	TestTrue(TEXT("Irradiance untouched"), IsNearlyEqual(AfterMove.Light.IrradianceEnvironmentMap, Before.Light.IrradianceEnvironmentMap, 0.0f));

	for (int32 Index = 1; Index <= 100; ++Index)
	{
		Light->SetIndirectLightingIntensity(float(Index));
	}
	TestWorld.PumpScene();
	TestEqual(TEXT("Last of 100 setter calls wins"), TestWorld.ReadState().Light.IndirectLightingIntensity, 100.0f);
	return true;
}

// A setter reaches the renderer at the next scene update, not after a flush alone.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightTimingSetterTest, "Timing.SetterWithoutSceneUpdate")
bool FSkyLightTimingSetterTest::RunTest(const FString& Parameters)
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
	const float IntensityBefore = TestWorld.ReadState().Light.IndirectLightingIntensity;
	Light->SetIndirectLightingIntensity(5.0f);
	FlushRenderingCommands();
	TestNotEqual(TEXT("Setter changes the value"), IntensityBefore, 5.0f);
	TestEqual(TEXT("Setter not visible after a flush alone"), TestWorld.ReadState(/*bUpdateScene=*/false).Light.IndirectLightingIntensity, IntensityBefore);
	TestEqual(TEXT("Setter visible after a scene update"), TestWorld.ReadState().Light.IndirectLightingIntensity, 5.0f);

	UTextureCube* DarkCubemap = LoadGrayCubemap(0);
	Light->SetCubemapBlend(DarkCubemap, LoadGrayCubemap(2), 0.25f);
	TestWorld.CaptureAndPump();
	const float QuarterBrightness = TestWorld.ReadState().Light.AverageBrightness;
	Light->SetCubemapBlend(DarkCubemap, LoadGrayCubemap(2), 0.75f);
	FlushRenderingCommands();
	TestEqual(TEXT("Blend fraction not visible after a flush alone"), TestWorld.ReadState(/*bUpdateScene=*/false).Light.BlendFraction, 0.25f);
	const FSkyLightRenderState Blended = TestWorld.ReadState();
	TestEqual(TEXT("Blend fraction visible after a scene update"), Blended.Light.BlendFraction, 0.75f);
	TestTrue(TEXT("Blended brightness visible after a scene update"), Blended.Light.AverageBrightness > QuarterBrightness);

	// Recorded on the game thread as the light registers, before the renderer adds it.
	TestFalse(TEXT("Lighting build query with a movable light"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));
	TestWorld.DestroyLight(Light);
	USkyLightComponent* Stationary = TestWorld.SpawnCubemapLight(LoadGrayCubemap(1), EComponentMobility::Stationary);
	TestWorld.TickCaptures();
	TestTrue(TEXT("Lighting build query after register"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));
	TestTrue(TEXT("Stationary light is active"), TestWorld.ReadState().ActiveComponent == Stationary);
	TestWorld.DestroyLight(Stationary);
	TestWorld.EndFrame();
	TestFalse(TEXT("Lighting build query after unregister"), USkyLightComponent::HasSkyLightRequiringLightingBuild(TestWorld.GetWorld()));
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightOrderTest, "Order.MostRecentlyEnabledWins")
bool FSkyLightOrderTest::RunTest(const FString& Parameters)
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
	auto TestActive = [this, &TestWorld](const TCHAR* What, const USkyLightComponent* Expected)
	{
		TestWorld.PumpScene();
		TestTrue(What, TestWorld.ReadState().ActiveComponent == Expected);
	};

	USkyLightComponent* A = TestWorld.SpawnCapturedLight(0);
	USkyLightComponent* B = TestWorld.SpawnCapturedLight(2);
	TestActive(TEXT("A, B: B"), B);

	A->ReregisterComponent();
	TestActive(TEXT("Re-register A: A"), A);
	B->MarkRenderStateDirty();
	TestActive(TEXT("Dirty B: B"), B);

	B->SetVisibility(false);
	TestActive(TEXT("Hide B: A"), A);
	B->SetVisibility(true);
	TestActive(TEXT("Show B: B"), B);

	const FSkyLightRenderState Before = TestWorld.ReadState();
	TestWorld.DestroyLight(A);
	TestWorld.PumpScene();
	const FSkyLightRenderState After = TestWorld.ReadState();
	TestTrue(TEXT("Destroy the non-active light: B stays"), After.ActiveComponent == B);
	TestTrue(TEXT("Destroy the non-active light: same texture"), After.Texture == Before.Texture);
	TestEqual(TEXT("Destroy the non-active light: same brightness"), After.Light.AverageBrightness, Before.Light.AverageBrightness);

	A = TestWorld.SpawnCapturedLight(0);
	TestActive(TEXT("B, A: A"), A);
	TestWorld.DestroyLight(A);
	TestActive(TEXT("Destroy A: B"), B);
	TestWorld.DestroyLight(B);
	TestActive(TEXT("Destroy B: none"), nullptr);

	// Both captured for the first time in the same tick: the queue runs backwards and each capture applies the pending re-creates,
	// so the one spawned first is captured, and enabled, last.
	USkyLightComponent* C = TestWorld.SpawnCubemapLight(LoadGrayCubemap(0));
	USkyLightComponent* D = TestWorld.SpawnCubemapLight(LoadGrayCubemap(2));
	TestWorld.TickCaptures();
	TestActive(TEXT("C, D in one frame: C"), C);
	TestWorld.DestroyLight(C);
	TestWorld.DestroyLight(D);
	D = TestWorld.SpawnCubemapLight(LoadGrayCubemap(2));
	C = TestWorld.SpawnCubemapLight(LoadGrayCubemap(0));
	TestWorld.TickCaptures();
	TestActive(TEXT("D, C in one frame: D"), D);
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightGameThreadCountTest, "GameThread.HasAnyLights")
bool FSkyLightGameThreadCountTest::RunTest(const FString& Parameters)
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

	// Read on the game thread with no flush and no scene update.
	FSceneInterface* Scene = TestWorld.GetWorld()->Scene;
	TestFalse(TEXT("Empty scene"), Scene->HasAnyLights());
	USkyLightComponent* Light = TestWorld.SpawnRealTimeLight();
	TestWorld.EndFrame();
	TestTrue(TEXT("Registered"), Scene->HasAnyLights());
	Light->SetVisibility(false);
	TestWorld.EndFrame();
	TestFalse(TEXT("Hidden"), Scene->HasAnyLights());
	Light->SetVisibility(true);
	TestWorld.EndFrame();
	TestTrue(TEXT("Shown"), Scene->HasAnyLights());
	TestWorld.DestroyLight(Light);
	TestFalse(TEXT("Destroyed"), Scene->HasAnyLights());
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightLifetimeTest, "Lifetime")
bool FSkyLightLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	FSkyLightCVarScope CVars;
	{
		FSkyLightTestWorld TestWorld(*this);
		if (!TestWorld.IsValid())
		{
			return false;
		}

		USkyLightComponent* Transient = TestWorld.SpawnRealTimeLight();
		// Registers it with the renderer: the spawn only marks its render state dirty.
		TestWorld.EndFrame();
		TestTrue(TEXT("Create and destroy in one frame: registered"), TestWorld.GetWorld()->Scene->HasAnyLights());
		TestWorld.DestroyLight(Transient);
		TestWorld.PumpScene();
		TestFalse(TEXT("Create and destroy in one frame: no light"), TestWorld.ReadState().HasLight());

		// Destroy and collect while the capture commands are still queued on the render thread.
		USkyLightComponent* Captured = TestWorld.SpawnCubemapLight(LoadGrayCubemap(1));
		TestWorld.TickCaptures(/*bFlush=*/false);
		TestWorld.DestroyLight(Captured);
		TestWorld.CollectGarbage();
		TestWorld.PumpScene();
		TestFalse(TEXT("Destroy and collect with a capture in flight: no light"), TestWorld.ReadState().HasLight());

		USkyLightComponent* Light = TestWorld.SpawnCapturedLight();
		const FSkyLightRenderState Before = TestWorld.ReadState();
		Light->ReregisterComponent();
		TestWorld.PumpScene();
		const FSkyLightRenderState After = TestWorld.ReadState();
		TestTrue(TEXT("Re-register keeps the processed texture"), After.Texture == Before.Texture && After.Texture != nullptr);
		TestEqual(TEXT("Re-registered texture is still initialized"), After.TextureNumMips, Before.TextureNumMips);
		TestTrue(TEXT("Re-registered irradiance"), IsNearlyEqual(After.Light.IrradianceEnvironmentMap, Before.Light.IrradianceEnvironmentMap, 0.0f));

		// The world goes away with a capture in flight.
		Light->RecaptureSky();
		TestWorld.TickCaptures(/*bFlush=*/false);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
