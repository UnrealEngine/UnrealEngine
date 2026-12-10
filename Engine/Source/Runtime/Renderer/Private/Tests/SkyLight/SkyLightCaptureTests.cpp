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
#include "SkyLightTestUtils.h"

namespace UE::Renderer::Private::SkyLightTests
{

struct FCaptureValues
{
	FSHVectorRGB3 Irradiance;
	float AverageBrightness = 0.0f;
};

static FCaptureValues GetCaptureValues(const FSkyLightRenderState& State)
{
	return FCaptureValues{ State.Light.IrradianceEnvironmentMap, State.Light.AverageBrightness };
}

/** Values the renderer gets from an unblended 32x32 capture of a gray cubemap. */
static FCaptureValues CaptureGray(FSkyLightTestWorld& TestWorld, int32 GrayIndex)
{
	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(GrayIndex);
	const FCaptureValues Values = GetCaptureValues(TestWorld.ReadState());
	TestWorld.DestroyLight(Light);
	TestWorld.PumpScene();
	return Values;
}

static FCaptureValues Lerp(const FCaptureValues& A, const FCaptureValues& B, float Alpha)
{
	return FCaptureValues{ A.Irradiance * (1.0f - Alpha) + B.Irradiance * Alpha, FMath::Lerp(A.AverageBrightness, B.AverageBrightness, Alpha) };
}

static void TestCaptureValues(FAutomationTestBase& Test, const TCHAR* What, const FSkyLightRenderState& State, const FCaptureValues& Expected)
{
	if (Test.TestTrue(FString::Printf(TEXT("%s: light is active"), What), State.HasLight()))
	{
		Test.TestTrue(FString::Printf(TEXT("%s: irradiance"), What), IsNearlyEqual(State.Light.IrradianceEnvironmentMap, Expected.Irradiance));
		Test.TestEqual(FString::Printf(TEXT("%s: average brightness"), What), State.Light.AverageBrightness, Expected.AverageBrightness, 1.e-4f);
	}
}

} // namespace UE::Renderer::Private::SkyLightTests

IMPLEMENT_SKYLIGHT_TEST(FSkyLightCaptureCubemapTest, "Capture.Cubemap")
bool FSkyLightCaptureCubemapTest::RunTest(const FString& Parameters)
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

	// First capture. The proxy created while the capture is still in flight must end up with the captured values, not the defaults.
	USkyLightComponent* Light = TestWorld.SpawnCubemapLight(LoadGrayCubemap(0));
	TestWorld.TickCaptures(/*bFlush=*/false);
	TestWorld.PumpScene();
	const FSkyLightRenderState Dark = TestWorld.ReadState();
	if (!TestTrue(TEXT("First capture: light is active"), Dark.HasLight()))
	{
		return false;
	}
	TestTrue(TEXT("First capture: renderer irradiance is the component's"), IsNearlyEqual(Dark.Light.IrradianceEnvironmentMap, Light->GetIrradianceEnvironmentMap(), 0.0f));
	TestTrue(TEXT("First capture: irradiance is not the default"), GetLuminance(Dark.Light.IrradianceEnvironmentMap) > 0.0f);
	TestTrue(TEXT("First capture: renderer texture is the component's"), Dark.Texture == Light->GetProcessedSkyTexture());
	TestEqual(TEXT("Texture size"), Dark.TextureSize, 32u);
	TestEqual(TEXT("Texture mips"), Dark.TextureNumMips, 6u);

	// Recapture, again read with the capture in flight when the proxy is re-created.
	Light->SetCubemap(LoadGrayCubemap(1));
	TestWorld.TickCaptures(/*bFlush=*/false);
	TestWorld.PumpScene();
	const FSkyLightRenderState Mid = TestWorld.ReadState();
	Light->SetCubemap(LoadGrayCubemap(2));
	TestWorld.TickCaptures(/*bFlush=*/false);
	TestWorld.PumpScene();
	const FSkyLightRenderState Bright = TestWorld.ReadState();
	TestTrue(TEXT("Recapture: renderer irradiance is the component's"), IsNearlyEqual(Bright.Light.IrradianceEnvironmentMap, Light->GetIrradianceEnvironmentMap(), 0.0f));
	TestTrue(TEXT("Recapture keeps the texture"), Bright.Texture == Dark.Texture);
	const float DarkLuminance = GetLuminance(Dark.Light.IrradianceEnvironmentMap);
	const float MidLuminance = GetLuminance(Mid.Light.IrradianceEnvironmentMap);
	const float BrightLuminance = GetLuminance(Bright.Light.IrradianceEnvironmentMap);
	TestTrue(FString::Printf(TEXT("Irradiance dark %f < gray %f < light %f"), DarkLuminance, MidLuminance, BrightLuminance), DarkLuminance < MidLuminance && MidLuminance < BrightLuminance);

	Light->CubemapResolution = 64;
	Light->SetCaptureIsDirty();
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Resized = TestWorld.ReadState();
	TestEqual(TEXT("Resolution change: texture size"), Resized.TextureSize, 64u);
	TestEqual(TEXT("Resolution change: texture mips"), Resized.TextureNumMips, 7u);
	TestTrue(TEXT("Resolution change: new texture"), Resized.Texture != Dark.Texture);
	TestEqual(TEXT("Resolution change: proxy resolution"), Resized.Light.CaptureCubeMapResolution, 64u);

	// Gray cubes cannot show a rotation.
	Light->SetCubemap(CreateFaceColorCubemap());
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Unrotated = TestWorld.ReadState();
	Light->SetSourceCubemapAngle(90.0f);
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Rotated = TestWorld.ReadState();
	TestTrue(TEXT("Angle change keeps the texture"), Rotated.Texture == Unrotated.Texture);
	TestFalse(TEXT("Angle change rotates the irradiance"), IsNearlyEqual(Rotated.Light.IrradianceEnvironmentMap, Unrotated.Light.IrradianceEnvironmentMap, 1.e-2f));
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightCaptureBlendTest, "Capture.Blend")
bool FSkyLightCaptureBlendTest::RunTest(const FString& Parameters)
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
	UTextureCube* DarkCubemap = LoadGrayCubemap(0);
	UTextureCube* MidCubemap = LoadGrayCubemap(1);
	UTextureCube* BrightCubemap = LoadGrayCubemap(2);
	const FCaptureValues Dark = CaptureGray(TestWorld, 0);
	const FCaptureValues Bright = CaptureGray(TestWorld, 2);
	UTEST_TRUE(TEXT("The two references differ"), Bright.AverageBrightness > Dark.AverageBrightness);

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(0);
	const FSkyLightRenderState Before = TestWorld.ReadState();

	// A fraction with no destination is full source.
	Light->SetCubemapBlend(DarkCubemap, nullptr, 0.5f);
	TestWorld.CaptureAndPump();
	TestEqual(TEXT("No destination: fraction"), TestWorld.ReadState().Light.BlendFraction, 0.0f);
	TestCaptureValues(*this, TEXT("No destination"), TestWorld.ReadState(), Dark);

	// Only the destination is queued: were the source recaptured, it would pick up the gray cubemap.
	Light->SetCubemapBlend(DarkCubemap, BrightCubemap, 0.25f);
	Light->Cubemap = MidCubemap;
	TestWorld.CaptureAndPump();
	Light->Cubemap = DarkCubemap;
	const FSkyLightRenderState Quarter = TestWorld.ReadState();
	TestEqual(TEXT("0.25: fraction"), Quarter.Light.BlendFraction, 0.25f);
	TestCaptureValues(*this, TEXT("0.25"), Quarter, Lerp(Dark, Bright, 0.25f));
	TestTrue(TEXT("0.25: destination texture"), Quarter.Light.BlendDestinationTexture != nullptr);
	TestTrue(TEXT("0.25: source texture kept"), Quarter.Texture == Before.Texture);

	Light->SetCubemapBlend(DarkCubemap, BrightCubemap, 0.5f);
	TestWorld.PumpScene();
	const FSkyLightRenderState Half = TestWorld.ReadState();
	TestEqual(TEXT("0.5: fraction"), Half.Light.BlendFraction, 0.5f);
	TestCaptureValues(*this, TEXT("0.5"), Half, Lerp(Dark, Bright, 0.5f));
	TestTrue(TEXT("Fraction change does not re-create the light"), Half.ProxyId == Quarter.ProxyId);

	// At 1 the destination values are used as the source, and the fraction stays 1.
	Light->SetCubemapBlend(DarkCubemap, BrightCubemap, 1.0f);
	TestWorld.PumpScene();
	const FSkyLightRenderState Full = TestWorld.ReadState();
	TestEqual(TEXT("1: fraction"), Full.Light.BlendFraction, 1.0f);
	TestCaptureValues(*this, TEXT("1"), Full, Bright);

	Light->SetCubemapBlend(DarkCubemap, BrightCubemap, 0.0f);
	TestWorld.PumpScene();
	TestCaptureValues(*this, TEXT("0"), TestWorld.ReadState(), Dark);
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightCaptureSourcesTest, "Capture.Sources")
bool FSkyLightCaptureSourcesTest::RunTest(const FString& Parameters)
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

	USkyLightComponent* SceneLight = TestWorld.SpawnLight([](USkyLightComponent& Component)
		{
			Component.SetMobility(EComponentMobility::Movable);
			Component.CubemapResolution = 32;
		});
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState SceneState = TestWorld.ReadState();
	TestTrue(TEXT("Captured scene: light is active"), SceneState.ActiveComponent == SceneLight);
	TestEqual(TEXT("Captured scene: texture size"), SceneState.TextureSize, 32u);
	TestWorld.DestroyLight(SceneLight);

	// A real time light is dropped from the game thread queue.
	USkyLightComponent* RealTimeLight = TestWorld.SpawnRealTimeLight();
	RealTimeLight->RecaptureSky();
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState RealTimeState = TestWorld.ReadState();
	TestTrue(TEXT("Real time: light is active"), RealTimeState.ActiveComponent == RealTimeLight);
	TestTrue(TEXT("Real time: no game thread capture"), RealTimeState.Texture == nullptr && RealTimeLight->GetProcessedSkyTexture() == nullptr);

	// With the feature off, the same light falls back to the game thread capture.
	CVars.Set(TEXT("r.SkyLight.RealTimeReflectionCapture"), 0);
	RealTimeLight->RecaptureSky();
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState FallbackState = TestWorld.ReadState();
	if (TestTrue(TEXT("Real time off: light is active"), FallbackState.ActiveComponent == RealTimeLight))
	{
		TestFalse(TEXT("Real time off: proxy flag"), FallbackState.Light.bRealTimeCaptureEnabled);
		TestTrue(TEXT("Real time off: game thread capture"), FallbackState.Texture != nullptr);
	}
	CVars.Set(TEXT("r.SkyLight.RealTimeReflectionCapture"), 1);
	TestWorld.DestroyLight(RealTimeLight);
	TestWorld.PumpScene();

	// A recapture re-registers the light, which makes it the active one.
	USkyLightComponent* A = TestWorld.SpawnCapturedLight(0);
	USkyLightComponent* B = TestWorld.SpawnCapturedLight(2);
	TestTrue(TEXT("A, B: B"), TestWorld.ReadState().ActiveComponent == B);
	A->RecaptureSky();
	TestWorld.CaptureAndPump();
	TestTrue(TEXT("Recapture A: A"), TestWorld.ReadState().ActiveComponent == A);
	TestWorld.DestroyLight(A);

	// Construction script rerun: the capture is handed to the new component, which must not recapture its own (dark) cubemap.
	TestWorld.PumpScene();
	const FSkyLightRenderState Original = TestWorld.ReadState();
	TStructOnScope<FActorComponentInstanceData> InstanceData = B->GetComponentInstanceData();
	USkyLightComponent* Replacement = TestWorld.SpawnCubemapLight(LoadGrayCubemap(0));
	Replacement->ApplyComponentInstanceData(InstanceData.Cast<FPrecomputedSkyLightInstanceData>());
	TestWorld.DestroyLight(B);
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Handed = TestWorld.ReadState();
	if (TestTrue(TEXT("Instance data: replacement is active"), Handed.ActiveComponent == Replacement))
	{
		TestTrue(TEXT("Instance data: texture handed over"), Handed.Texture == Original.Texture);
		TestCaptureValues(*this, TEXT("Instance data: no recapture"), Handed, GetCaptureValues(Original));
	}
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightCaptureQueueTest, "Capture.Queue")
bool FSkyLightCaptureQueueTest::RunTest(const FString& Parameters)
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
	UTextureCube* DarkCubemap = LoadGrayCubemap(0);
	UTextureCube* BrightCubemap = LoadGrayCubemap(2);
	const FCaptureValues Dark = CaptureGray(TestWorld, 0);
	const FCaptureValues Bright = CaptureGray(TestWorld, 2);

	// Cubemap is written directly, so only a capture that actually runs changes what the renderer sees.
	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(0);
	const FSkyLightRenderState Before = TestWorld.ReadState();
	for (int32 Index = 0; Index < 10; ++Index)
	{
		Light->SetCaptureIsDirty();
	}
	Light->Cubemap = BrightCubemap;
	TestWorld.PumpScene();
	const FSkyLightRenderState Queued = TestWorld.ReadState();
	TestCaptureValues(*this, TEXT("Queued, not ticked: previous capture stays"), Queued, Dark);
	TestTrue(TEXT("Queued, not ticked: previous texture stays"), Queued.Texture == Before.Texture && Queued.TextureNumMips == Before.TextureNumMips);
	TestWorld.CaptureAndPump();
	TestCaptureValues(*this, TEXT("Ticked: captured"), TestWorld.ReadState(), Bright);
	Light->Cubemap = DarkCubemap;
	TestWorld.CaptureAndPump();
	TestCaptureValues(*this, TEXT("10 requests, one capture"), TestWorld.ReadState(), Bright);

	// The queue is global, the tick is per world.
	{
		FSkyLightTestWorld OtherWorld(*this);
		USkyLightComponent* OtherLight = OtherWorld.SpawnCubemapLight(BrightCubemap);
		Light->SetCaptureIsDirty();
		OtherWorld.CaptureAndPump();
		TestWorld.PumpScene();
		TestTrue(TEXT("Other world ticked: its light is captured"), OtherWorld.ReadState().ActiveComponent == OtherLight);
		TestCaptureValues(*this, TEXT("Other world ticked: this world's request stays queued"), TestWorld.ReadState(), Bright);
		TestWorld.CaptureAndPump();
		TestCaptureValues(*this, TEXT("This world ticked"), TestWorld.ReadState(), Dark);
	}

	USkyLightComponent* Second = TestWorld.SpawnCapturedLight(0);
	Light->Cubemap = BrightCubemap;
	Second->Cubemap = BrightCubemap;
	TestWorld.GetWorld()->UpdateAllSkyCaptures();
	TestWorld.PumpScene();
	TestCaptureValues(*this, TEXT("UpdateAllSkyCaptures: one light"), TestWorld.ReadState(), Bright);
	TestWorld.DestroyLight(TestWorld.ReadState().ActiveComponent == Second ? Second : Light);
	TestWorld.PumpScene();
	TestCaptureValues(*this, TEXT("UpdateAllSkyCaptures: the other light"), TestWorld.ReadState(), Bright);
	USkyLightComponent* Remaining = const_cast<USkyLightComponent*>(TestWorld.ReadState().ActiveComponent);
	if (!TestNotNull(TEXT("UpdateAllSkyCaptures: a light remains"), Remaining))
	{
		return false;
	}

	// Every tick recaptures and re-creates, and nothing accumulates.
	CVars.Set(TEXT("r.SkylightUpdateEveryFrame"), 1);
	const FSkyLightRenderState EveryFrameBefore = TestWorld.ReadState();
	for (int32 Tick = 0; Tick < 20; ++Tick)
	{
		const bool bBright = (Tick % 2) == 0;
		Remaining->Cubemap = bBright ? BrightCubemap : DarkCubemap;
		TestWorld.CaptureAndPump();
		const FSkyLightRenderState State = TestWorld.ReadState();
		TestCaptureValues(*this, *FString::Printf(TEXT("Update every frame, tick %d"), Tick), State, bBright ? Bright : Dark);
		TestTrue(TEXT("Update every frame: same light and texture"), State.ActiveComponent == Remaining && State.Texture == EveryFrameBefore.Texture);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
