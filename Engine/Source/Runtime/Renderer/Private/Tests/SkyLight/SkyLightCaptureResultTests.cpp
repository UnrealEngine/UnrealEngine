// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ComponentInstanceDataCache.h"
#include "Components/SkyLightComponent.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Math/Float16.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "SkyLightCaptureResult.h"
#include "Async/Async.h"
#include "SkyLightTestUtils.h"
#include "TextureResource.h"

#include <atomic>

// What a capture leaves on the component and what its readers see: instance data, resolution changes, the FP32 color scale, other capture drivers.
namespace UE::Renderer::Private::SkyLightTests
{

/** Twice the FP16 range: the capture rescales it into FP16 and the light color by 2. */
static constexpr float DoubleFloat16Max = 2.0f * FFloat16::MaxF16Float;

static bool IsNearlyEqual(const FLinearColor& A, const FLinearColor& B)
{
	return A.Equals(B, 1.e-3f);
}

/** What FActorTransactionAnnotation and RerunConstructionScripts do with the instance data: the old component goes, the new one gets the data. */
static USkyLightComponent* ReplaceWithInstanceData(FSkyLightTestWorld& TestWorld, USkyLightComponent* Original, UTextureCube* Cubemap)
{
	TStructOnScope<FActorComponentInstanceData> InstanceData = Original->GetComponentInstanceData();
	USkyLightComponent* Replacement = TestWorld.SpawnCubemapLight(Cubemap);
	TestWorld.DestroyLight(Original);
	Replacement->ApplyComponentInstanceData(InstanceData.Cast<FPrecomputedSkyLightInstanceData>());
	TestWorld.PumpScene();
	return Replacement;
}

} // namespace UE::Renderer::Private::SkyLightTests

// The replacement shares the texture and keeps its own color scale, which starts at white and is only written by its own captures.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightInstanceDataColorScaleTest, "InstanceData.ConstructionScriptColorScale")
bool FSkyLightInstanceDataColorScaleTest::RunTest(const FString& Parameters)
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

	UTextureCube* Cubemap = CreateFloat32Cubemap(DoubleFloat16Max);
	USkyLightComponent* Original = TestWorld.SpawnCubemapLight(Cubemap);
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Before = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Original light captured"), Before.HasLight() && Before.ActiveComponent == Original);
	TestTrue(TEXT("FP32 capture rescales the original"), IsNearlyEqual(Before.Light.SpecifiedCubemapColorScale, FLinearColor(2.0f, 2.0f, 2.0f, 1.0f)));

	USkyLightComponent* Replacement = ReplaceWithInstanceData(TestWorld, Original, Cubemap);
	const FSkyLightRenderState After = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Replacement is the sky light"), After.HasLight() && After.ActiveComponent == Replacement);
	TestTrue(TEXT("Replacement shares the processed texture"), After.Texture == Before.Texture);
	TestTrue(TEXT("Replacement keeps the irradiance"), IsNearlyEqual(After.Light.IrradianceEnvironmentMap, Before.Light.IrradianceEnvironmentMap));
	TestTrue(TEXT("Replacement has its own color scale"), IsNearlyEqual(After.Light.SpecifiedCubemapColorScale, FLinearColor::White));
	return true;
}

// The instance data holds the values of its time: a later recapture of the original into the same texture does not change what it restores.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightInstanceDataUndoTest, "InstanceData.UndoAfterRecapture")
bool FSkyLightInstanceDataUndoTest::RunTest(const FString& Parameters)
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

	USkyLightComponent* Original = TestWorld.SpawnCapturedLight(0);
	const FSkyLightRenderState Dark = TestWorld.ReadState();
	TStructOnScope<FActorComponentInstanceData> Transaction = Original->GetComponentInstanceData();

	Original->SetCubemap(LoadGrayCubemap(2));
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Bright = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Recapture into the same texture"), Bright.Texture == Dark.Texture && Bright.Light.AverageBrightness > Dark.Light.AverageBrightness);

	USkyLightComponent* Restored = TestWorld.SpawnCubemapLight(LoadGrayCubemap(2));
	TestWorld.DestroyLight(Original);
	Restored->ApplyComponentInstanceData(Transaction.Cast<FPrecomputedSkyLightInstanceData>());
	TestWorld.PumpScene();
	const FSkyLightRenderState Undone = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Restored light is the sky light"), Undone.HasLight() && Undone.ActiveComponent == Restored);
	TestTrue(TEXT("Undo restores the irradiance of the transaction"), IsNearlyEqual(Undone.Light.IrradianceEnvironmentMap, Dark.Light.IrradianceEnvironmentMap));
	TestEqual(TEXT("Undo restores the brightness of the transaction"), Undone.Light.AverageBrightness, Dark.Light.AverageBrightness, 1.e-4f);
	TestTrue(TEXT("Game thread irradiance of the restored light"), IsNearlyEqual(Restored->GetIrradianceEnvironmentMap(), Dark.Light.IrradianceEnvironmentMap));
	TestTrue(TEXT("Restored light shares the texture"), Undone.Texture == Dark.Texture);
	return true;
}

// GPULightmass and the other game thread readers see the previous capture's values while a capture into a new texture is in flight.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightResolutionChangeValuesTest, "Capture.ResolutionChangeKeepsValues")
bool FSkyLightResolutionChangeValuesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("Skipped: needs a render thread to hold a capture in flight."));
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(1);
	const FSHVectorRGB3 Previous = Light->GetIrradianceEnvironmentMap();
	UTEST_TRUE(TEXT("First capture has irradiance"), GetLuminance(Previous) > 0.0f);

	Light->CubemapResolution = 64;
	Light->SetCubemap(LoadGrayCubemap(2));
	FEvent* ReleaseRenderThread = FPlatformProcess::GetSynchEventFromPool();
	bool bHeld = false;
	ENQUEUE_RENDER_COMMAND(SkyLightTestHoldCapture)([ReleaseRenderThread, &bHeld](FRHICommandListImmediate&)
		{
			bHeld = ReleaseRenderThread->Wait(10000);
		});
	USkyLightComponent::UpdateSkyCaptureContents(TestWorld.GetWorld());
	const FSHVectorRGB3 InFlight = Light->GetIrradianceEnvironmentMap();
	ReleaseRenderThread->Trigger();
	FlushRenderingCommands();
	FPlatformProcess::ReturnSynchEventToPool(ReleaseRenderThread);
	TestTrue(TEXT("The render thread was held during the capture"), bHeld);
	TestTrue(TEXT("Game thread readers keep the previous capture until the new one lands"), IsNearlyEqual(InFlight, Previous));

	TestWorld.PumpScene();
	const FSkyLightRenderState After = TestWorld.ReadState();
	TestEqual(TEXT("New texture at the new resolution"), After.TextureSize, 64u);
	TestTrue(TEXT("New capture landed"), GetLuminance(Light->GetIrradianceEnvironmentMap()) > GetLuminance(Previous));
	TestTrue(TEXT("Renderer reads the new capture"), IsNearlyEqual(After.Light.IrradianceEnvironmentMap, Light->GetIrradianceEnvironmentMap()));
	return true;
}

// A resolution change while a capture is still writing the previous result waits for that capture, then starts from its values.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightResolutionChangeInFlightTest, "Capture.ResolutionChangeWaitsForCaptureInFlight")
bool FSkyLightResolutionChangeInFlightTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}
	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("Skipped: needs a render thread to hold a capture in flight."));
		return true;
	}
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld TestWorld(*this);
	if (!TestWorld.IsValid())
	{
		return false;
	}

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(0);
	const float DarkLuminance = GetLuminance(Light->GetIrradianceEnvironmentMap());
	// Loaded before the hold: its compilation can flush rendering commands.
	UTextureCube* LightCubemap = LoadGrayCubemap(2);

	FEvent* ReleaseRenderThread = FPlatformProcess::GetSynchEventFromPool();
	bool bHeld = false;
	ENQUEUE_RENDER_COMMAND(SkyLightTestHoldCapture)([ReleaseRenderThread, &bHeld](FRHICommandListImmediate&)
		{
			bHeld = ReleaseRenderThread->Wait(10000);
		});
	// Same resolution: queued behind the hold, this capture writes the result the light already has.
	Light->SetCubemap(LightCubemap);
	USkyLightComponent::UpdateSkyCaptureContents(TestWorld.GetWorld());

	Light->CubemapResolution = 64;
	Light->RecaptureSky();
	std::atomic<bool> bUpdateStarted = false;
	std::atomic<bool> bReleased = false;
	// Its own thread, so busy task workers cannot outlast the hold. The delay counts from the start of the update below.
	TFuture<void> Release = Async(EAsyncExecution::Thread, [ReleaseRenderThread, &bUpdateStarted, &bReleased]()
		{
			while (!bUpdateStarted)
			{
				FPlatformProcess::Sleep(0.001f);
			}
			FPlatformProcess::Sleep(0.25f);
			bReleased = true;
			ReleaseRenderThread->Trigger();
		});
	bUpdateStarted = true;
	USkyLightComponent::UpdateSkyCaptureContents(TestWorld.GetWorld());
	const bool bWaitedForRelease = bReleased;
	const float SeededLuminance = GetLuminance(Light->GetIrradianceEnvironmentMap());
	Release.Wait();
	FlushRenderingCommands();
	FPlatformProcess::ReturnSynchEventToPool(ReleaseRenderThread);
	TestTrue(TEXT("The render thread was held during the first capture"), bHeld);
	TestTrue(TEXT("The resolution change waited for the capture in flight"), bWaitedForRelease);
	TestTrue(TEXT("The new result starts from the values of the capture in flight"), SeededLuminance > DarkLuminance);

	TestWorld.PumpScene();
	TestEqual(TEXT("New texture at the new resolution"), TestWorld.ReadState().TextureSize, 64u);
	return true;
}

// An FP32 capture above the FP16 range rescales the light color; a later capture of a regular cubemap resets it.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightFloat32ColorScaleTest, "Capture.Float32ColorScale")
bool FSkyLightFloat32ColorScaleTest::RunTest(const FString& Parameters)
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

	USkyLightComponent* Light = TestWorld.SpawnCubemapLight(CreateFloat32Cubemap(DoubleFloat16Max));
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Scaled = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Light captured"), Scaled.HasLight());
	TestTrue(TEXT("Color scale"), IsNearlyEqual(Scaled.Light.SpecifiedCubemapColorScale, FLinearColor(2.0f, 2.0f, 2.0f, 1.0f)));
	TestTrue(TEXT("Effective color"), IsNearlyEqual(Scaled.EffectiveColor, FLinearColor(Light->LightColor) * Light->Intensity * FLinearColor(2.0f, 2.0f, 2.0f, 1.0f)));

	Light->SetCubemap(CreateFloat32Cubemap(0.5f));
	TestWorld.CaptureAndPump();
	TestTrue(TEXT("Within the FP16 range the scale resets"), IsNearlyEqual(TestWorld.ReadState().Light.SpecifiedCubemapColorScale, FLinearColor::White));

	Light->SetCubemap(CreateFloat32Cubemap(DoubleFloat16Max));
	TestWorld.CaptureAndPump();
	TestTrue(TEXT("Color scale again"), IsNearlyEqual(TestWorld.ReadState().Light.SpecifiedCubemapColorScale, FLinearColor(2.0f, 2.0f, 2.0f, 1.0f)));
	Light->SetCubemap(LoadGrayCubemap(1));
	TestWorld.CaptureAndPump();
	TestTrue(TEXT("An FP16 cubemap resets the scale"), IsNearlyEqual(TestWorld.ReadState().Light.SpecifiedCubemapColorScale, FLinearColor::White));
	return true;
}

// The real time capture light of a time of day: the source is never captured, the blend destination capture still writes the light's scale.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightRealTimeBlendColorScaleTest, "Capture.RealTimeBlendFloat32ColorScale")
bool FSkyLightRealTimeBlendColorScaleTest::RunTest(const FString& Parameters)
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

	UTextureCube* Source = CreateFloat32Cubemap(1.0f);
	USkyLightComponent* Light = TestWorld.SpawnLight([Source](USkyLightComponent& Component)
		{
			Component.SetMobility(EComponentMobility::Movable);
			Component.bRealTimeCapture = true;
			Component.SourceType = SLS_SpecifiedCubemap;
			Component.Cubemap = Source;
			Component.CubemapResolution = 32;
		});
	TestWorld.CaptureAndPump();
	UTEST_TRUE(TEXT("Real time light"), TestWorld.ReadState().HasLight() && TestWorld.ReadState().Light.bRealTimeCaptureEnabled);
	TestNull(TEXT("A real time light never captures its source"), Light->GetProcessedSkyTexture());

	Light->SetCubemapBlend(Source, CreateFloat32Cubemap(DoubleFloat16Max), 0.5f);
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Blended = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Blend destination captured"), Blended.HasLight() && Blended.Light.BlendDestinationTexture != nullptr);
	TestEqual(TEXT("Blend fraction"), Blended.Light.BlendFraction, 0.5f);
	TestTrue(TEXT("Destination capture rescales the light"), IsNearlyEqual(Blended.Light.SpecifiedCubemapColorScale, FLinearColor(2.0f, 2.0f, 2.0f, 1.0f)));
	return true;
}

// The time of day transition: an FP32 source and an FP16 blend destination captured in one tick keep the source's scale.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightSameTickColorScaleTest, "Capture.SourceAndDestinationSameTickFloat32")
bool FSkyLightSameTickColorScaleTest::RunTest(const FString& Parameters)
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

	const FLinearColor DoubleScale(2.0f, 2.0f, 2.0f, 1.0f);
	USkyLightComponent* Light = TestWorld.SpawnCubemapLight(LoadGrayCubemap(1));
	Light->SetCubemapBlend(CreateFloat32Cubemap(DoubleFloat16Max), LoadGrayCubemap(2), 0.0f);
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState First = TestWorld.ReadState();
	UTEST_TRUE(TEXT("First capture of both"), First.HasLight() && First.Light.BlendDestinationTexture != nullptr);
	TestTrue(TEXT("First capture keeps the source's scale"), IsNearlyEqual(First.Light.SpecifiedCubemapColorScale, DoubleScale));

	Light->SetCubemapBlend(CreateFloat32Cubemap(DoubleFloat16Max), LoadGrayCubemap(0), 0.0f);
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState Transition = TestWorld.ReadState();
	TestTrue(TEXT("Recapture keeps the source's scale"), IsNearlyEqual(Transition.Light.SpecifiedCubemapColorScale, DoubleScale));
	TestTrue(TEXT("Effective color"), IsNearlyEqual(Transition.EffectiveColor, FLinearColor(Light->LightColor) * Light->Intensity * DoubleScale));
	return true;
}

// The lighting build's emissive capture uses a result of its own.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightEmissiveCaptureTest, "Capture.EmissiveRadiance")
bool FSkyLightEmissiveCaptureTest::RunTest(const FString& Parameters)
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

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(1);
	const FSkyLightRenderState Before = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Light captured"), Before.HasLight());
	const FSHVectorRGB3 Captured = Light->GetIrradianceEnvironmentMap();

	// A direct write queues no capture: only the emissive capture reads the brighter cubemap.
	Light->Cubemap = LoadGrayCubemap(2);
	FSHVectorRGB3 EmissiveIrradiance;
	TArray<FFloat16Color> EmissiveRadiance;
	Light->CaptureEmissiveRadianceEnvironmentCubeMap(EmissiveIrradiance, EmissiveRadiance);
	TestTrue(TEXT("Emissive irradiance of the brighter cubemap"), GetLuminance(EmissiveIrradiance) > GetLuminance(Captured));
	TestTrue(TEXT("Emissive radiance map"), EmissiveRadiance.Num() > 0);
	TestTrue(TEXT("The component's capture is untouched"), IsNearlyEqual(Light->GetIrradianceEnvironmentMap(), Captured));

	TestWorld.PumpScene();
	TestSameRenderData(*this, TEXT("The renderer's light is untouched"), TestWorld.ReadState(), Before);
	return true;
}

// Capture results are not serialized: a loaded light stays in the capture queue unless it is hidden.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightRecaptureOnLoadTest, "Capture.RecaptureOnLoad")
bool FSkyLightRecaptureOnLoadTest::RunTest(const FString& Parameters)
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

	USkyLightComponent* Hidden = TestWorld.SpawnLight([](USkyLightComponent& Component)
		{
			Component.SourceType = SLS_SpecifiedCubemap;
			Component.Cubemap = LoadGrayCubemap(0);
			Component.CubemapResolution = 32;
			Component.SetVisibleFlag(false);
		});
	Hidden->PostLoad();
	USkyLightComponent* Visible = TestWorld.SpawnCubemapLight(LoadGrayCubemap(2));
	Visible->PostLoad();
	TestWorld.CaptureAndPump();

	TestNull(TEXT("A hidden light is not captured after load"), Hidden->GetProcessedSkyTexture());
	TestNotNull(TEXT("A visible light is captured after load"), Visible->GetProcessedSkyTexture());
	TestTrue(TEXT("The loaded light reaches the renderer"), TestWorld.ReadState().ActiveComponent == Visible);
	return true;
}

#if WITH_EDITOR
// The editor capture status reaches the light the capture recreated, and a light with nothing to capture without a recreate.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightEditorCaptureStatusTest, "Update.EditorCaptureStatus")
bool FSkyLightEditorCaptureStatusTest::RunTest(const FString& Parameters)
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

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(1);
	TestEqual(TEXT("The capture's status reaches the light it recreated"), TestWorld.ReadState().SecondsToNextIncompleteCapture, 5.0f);

	Light->MarkRenderStateDirty();
	TestWorld.PumpScene();
	const FSkyLightRenderState Before = TestWorld.ReadState();
	TestEqual(TEXT("A recreate without a capture starts without a status"), Before.SecondsToNextIncompleteCapture, 0.0f);

	Light->Cubemap = nullptr;
	Light->SetCaptureIsDirty();
	TestWorld.CaptureAndPump();
	const FSkyLightRenderState After = TestWorld.ReadState();
	TestTrue(TEXT("Same light object"), After.ProxyId == Before.ProxyId);
	TestEqual(TEXT("Status written to the light"), After.SecondsToNextIncompleteCapture, 5.0f);
	return true;
}

// The status a capture keeps for the recreate it scheduled goes with an unregister before that recreate, as with the legacy proxy it was written to.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightUnregisterPendingStatusTest, "Update.UnregisterWithPendingStatus")
bool FSkyLightUnregisterPendingStatusTest::RunTest(const FString& Parameters)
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

	USkyLightComponent* Light = TestWorld.SpawnCapturedLight(1);
	Light->SetCaptureIsDirty();
	USkyLightComponent::UpdateSkyCaptureContents(TestWorld.GetWorld());
	FlushRenderingCommands();
	UTEST_TRUE(TEXT("The capture scheduled a recreate"), Light->IsRenderStateDirty());

	Light->UnregisterComponent();
	Light->RegisterComponent();
	TestWorld.PumpScene();
	const FSkyLightRenderState State = TestWorld.ReadState();
	UTEST_TRUE(TEXT("Registered again"), State.ActiveComponent == Light);
	TestEqual(TEXT("A later register starts without the status"), State.SecondsToNextIncompleteCapture, 0.0f);
	return true;
}
#endif

// The last reference of a capture result can go on the render thread: the texture is released there at once and deleted later.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightResultReleasedOnRenderThreadTest, "Capture.ResultReleasedOnRenderThread")
bool FSkyLightResultReleasedOnRenderThreadTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}

	TRefCountPtr<FSkyLightCaptureResult> Result = new FSkyLightCaptureResult(32);
	FTexture* Texture = Result->ProcessedTexture;
	FlushRenderingCommands();
	UTEST_TRUE(TEXT("Texture initialized"), Texture->IsInitialized());

	bool bReleasedOnRenderThread = false;
	ENQUEUE_RENDER_COMMAND(SkyLightTestReleaseResult)([Result = MoveTemp(Result), Texture, &bReleasedOnRenderThread](FRHICommandListImmediate&) mutable
		{
			Result = nullptr;
			bReleasedOnRenderThread = !Texture->IsInitialized();
		});
	FlushRenderingCommands();
	TestTrue(TEXT("Released by the last reference on the render thread"), bReleasedOnRenderThread);
	return true;
}

// The last reference can go on a worker, as a retired state stream tick drops it: the texture is released by a later render command.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightResultReleasedOnWorkerTest, "Capture.ResultReleasedOnWorker")
bool FSkyLightResultReleasedOnWorkerTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	if (!CanRunRenderTests(*this))
	{
		return true;
	}

	TRefCountPtr<FSkyLightCaptureResult> Result = new FSkyLightCaptureResult(32);
	FTexture* Texture = Result->ProcessedTexture;
	FlushRenderingCommands();
	UTEST_TRUE(TEXT("Texture initialized"), Texture->IsInitialized());

	bool bOnWorker = false;
	Async(EAsyncExecution::Thread, [Result = MoveTemp(Result), &bOnWorker]() mutable
		{
			bOnWorker = !IsInGameThread() && !IsInRenderingThread();
			Result = nullptr;
		}).Wait();
	UTEST_TRUE(TEXT("Last reference dropped on a worker"), bOnWorker);
	// Without a render thread the release is queued to the game thread.
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);

	bool bReleased = false;
	ENQUEUE_RENDER_COMMAND(SkyLightTestCheckReleased)([Texture, &bReleased](FRHICommandListImmediate&)
		{
			bReleased = !Texture->IsInitialized();
		});
	FlushRenderingCommands();
	TestTrue(TEXT("Released after the last reference went on a worker"), bReleased);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
