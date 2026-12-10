// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SkyLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "SceneInterface.h"
#include "SkyLightTestUtils.h"

namespace UE::Renderer::Private::SkyLightTests
{

constexpr int32 DefaultFacesPerFrame = 2;
/** 2 * ceil(6 / DefaultFacesPerFrame) + 10. */
constexpr int32 DefaultCycleFrames = 16;

static void CheckSlice(FFrameTest& FrameTest, const FSliceModel& Model, const FSkyLightRenderState& State)
{
	if (!Model.Matches(State))
	{
		FrameTest.Test.AddError(FString::Printf(TEXT("Frame %d: expected %s, got %s"), FrameTest.Frame, *Model.ToString(), *SliceToString(State)));
	}
}

/** Renders a frame, advances the model, and reports any difference with the renderer. */
static FSkyLightRenderState RenderAndCheckSlice(FFrameTest& FrameTest, FSliceModel& Model)
{
	const FSkyLightRenderState State = FrameTest.RenderAndRead();
	Model.RenderFrame(DefaultFacesPerFrame);
	CheckSlice(FrameTest, Model, State);
	return State;
}

/** Shared body of the mid-cycle tests: a real time light, MidCycle called once before frame 8 and Verify with that frame's state, then two more cycles. */
static void RunMidCycleTest(FAutomationTestBase& Test, TFunction<void(FFrameTest&, USkyLightComponent&, FSliceModel&)> MidCycle,
	TFunction<void(FFrameTest&, const FSkyLightRenderState&)> Verify = nullptr)
{
	RunFrameTest(Test, [Model = FSliceModel(), Light = static_cast<USkyLightComponent*>(nullptr), MidCycle = MoveTemp(MidCycle), Verify = MoveTemp(Verify)](FFrameTest& FrameTest) mutable
		{
			if (FrameTest.Frame == 0)
			{
				FrameTest.World.SpawnSky();
				Light = FrameTest.World.SpawnRealTimeLight();
			}
			if (FrameTest.Frame == 8)
			{
				MidCycle(FrameTest, *Light, Model);
			}
			const FSkyLightRenderState State = RenderAndCheckSlice(FrameTest, Model);
			if (FrameTest.Frame == 8 && Verify)
			{
				Verify(FrameTest, State);
			}
			return FrameTest.Frame >= 8 + 2 * DefaultCycleFrames + 2;
		});
}

} // namespace UE::Renderer::Private::SkyLightTests

// Frame 1 is a full capture; the 12 states then take 2 * ceil(6 / FacesPerFrame) + 10 frames per cycle.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightSliceScheduleTest, "RealTime.SliceSchedule")
bool FSkyLightSliceScheduleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunFrameTest(*this, [Model = FSliceModel()](FFrameTest& FrameTest) mutable
		{
			if (FrameTest.Frame == 0)
			{
				FrameTest.World.SpawnSky();
				FrameTest.World.SpawnRealTimeLight();
			}
			const FSkyLightRenderState State = RenderAndCheckSlice(FrameTest, Model);
			FrameTest.Test.TestTrue(TEXT("Capture is sampled from the first frame"), State.bCanSample);
			// First flip on frame 1 + 16 + 1.
			FrameTest.Test.TestEqual(TEXT("Ready index"), State.ReadyIndex, (FMath::Max(0, FrameTest.Frame - 1) / DefaultCycleFrames) % 2);
			return FrameTest.Frame >= 2 * DefaultCycleFrames + 2;
		});
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightSliceFrameIntervalTest, "RealTime.FrameInterval")
bool FSkyLightSliceFrameIntervalTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunFrameTest(*this, [Model = FSliceModel(), NumAdvances = 0](FFrameTest& FrameTest) mutable
		{
			constexpr uint32 Interval = 4;
			constexpr int32 NumFrames = 48;
			if (FrameTest.Frame == 0)
			{
				FrameTest.CVars.Set(TEXT("r.SkyLight.RealTimeReflectionCapture.TimeSlice.FrameInterval"), int32(Interval));
				FrameTest.World.SpawnSky();
				FrameTest.World.SpawnRealTimeLight();
			}
			const FSkyLightRenderState State = FrameTest.RenderAndRead();
			// The full capture and the first sliced frame are never skipped.
			if (FrameTest.Frame < 2 || (State.FrameNumberRenderThread % Interval) == 0)
			{
				Model.RenderFrame(DefaultFacesPerFrame);
				++NumAdvances;
			}
			CheckSlice(FrameTest, Model, State);
			if (FrameTest.Frame < NumFrames)
			{
				return false;
			}
			FrameTest.Test.TestTrue(FString::Printf(TEXT("Throttled: %d steps in %d frames"), NumAdvances, NumFrames), NumAdvances >= 8 && NumAdvances <= 2 + NumFrames / int32(Interval) + 2);
			return true;
		});
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightSliceUpdatesKeepCycleTest, "RealTime.UpdatesKeepCycle")
bool FSkyLightSliceUpdatesKeepCycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunMidCycleTest(*this, [](FFrameTest& FrameTest, USkyLightComponent& Light, FSliceModel& Model)
		{
			Light.SetIntensity(3.0f);
			Light.SetLowerHemisphereColor(FLinearColor::Red);
			Light.SetOcclusionContrast(0.5f);
			Light.GetOwner()->SetActorLocation(FVector(0.0, 0.0, 500.0));
		},
		[](FFrameTest& FrameTest, const FSkyLightRenderState& State)
		{
			FAutomationTestBase& Test = FrameTest.Test;
			Test.TestEqual(TEXT("Mid-cycle color"), State.EffectiveColor, FLinearColor(FColor::White) * 3.0f * State.Light.SpecifiedCubemapColorScale);
			Test.TestEqual(TEXT("Mid-cycle lower hemisphere color"), State.Light.LowerHemisphereColor, FLinearColor::Red);
			// Occlusion setters are not sent to a mobile scene.
			if (FrameTest.World.GetWorld()->Scene->GetFeatureLevel() > ERHIFeatureLevel::ES3_1)
			{
				Test.TestEqual(TEXT("Mid-cycle contrast"), State.Light.Contrast, 0.5f);
			}
			Test.TestEqual(TEXT("Mid-cycle capture position"), State.Light.CapturePosition, FVector(0.0, 0.0, 500.0));
		});
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightSliceRecreateRestartsTest, "RealTime.RecreateRestarts")
bool FSkyLightSliceRecreateRestartsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunMidCycleTest(*this, [](FFrameTest& FrameTest, USkyLightComponent& Light, FSliceModel& Model)
		{
			Light.MarkRenderStateDirty();
			Model.Reset();
		});
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightSliceResolutionChangeTest, "RealTime.ResolutionChange")
bool FSkyLightSliceResolutionChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunFrameTest(*this, [Model = FSliceModel(), Light = static_cast<USkyLightComponent*>(nullptr)](FFrameTest& FrameTest) mutable
		{
			if (FrameTest.Frame == 0)
			{
				FrameTest.World.SpawnSky();
				Light = FrameTest.World.SpawnRealTimeLight();
			}
			if (FrameTest.Frame == 8)
			{
				FrameTest.Test.TestEqual(TEXT("Convolved target size before the change"), FrameTest.World.ReadState(/*bUpdateScene=*/false).ConvolvedTargetSize, 32u);
				Light->CubemapResolution = 64;
				Light->MarkRenderStateDirty();
				Model.Reset();
			}
			const FSkyLightRenderState State = RenderAndCheckSlice(FrameTest, Model);
			if (FrameTest.Frame == 8)
			{
				// Not the address: the pool frees the old target right before it allocates the new one, which can get the same address.
				FrameTest.Test.TestEqual(TEXT("Convolved target reallocated at the new size"), State.ConvolvedTargetSize, 64u);
				FrameTest.Test.TestEqual(TEXT("Proxy resolution"), State.Light.CaptureCubeMapResolution, 64u);
			}
			return FrameTest.Frame >= 8 + DefaultCycleFrames + 2;
		});
	return true;
}

// Removing a light does not reset the slicing state, and the ready index is never invalidated: a real time light that becomes
// active this way samples the previous light's convolved cube until its own cycle completes.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightSliceDestroyTest, "RealTime.Destroy")
bool FSkyLightSliceDestroyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunFrameTest(*this, [Model = FSliceModel(), A = static_cast<USkyLightComponent*>(nullptr), B = static_cast<USkyLightComponent*>(nullptr), C = static_cast<USkyLightComponent*>(nullptr)](FFrameTest& FrameTest) mutable
		{
			if (FrameTest.Frame == 0)
			{
				FrameTest.World.SpawnSky();
				A = FrameTest.World.SpawnRealTimeLight();
				B = FrameTest.World.SpawnRealTimeLight();
				C = FrameTest.World.SpawnRealTimeLight();
			}
			if (FrameTest.Frame == 6)
			{
				FrameTest.World.DestroyLight(A);
			}
			if (FrameTest.Frame == 10)
			{
				FrameTest.World.DestroyLight(C);
			}
			if (FrameTest.Frame < 20)
			{
				const FSkyLightRenderState State = RenderAndCheckSlice(FrameTest, Model);
				FrameTest.Test.TestTrue(TEXT("Active light"), State.ActiveComponent == (FrameTest.Frame < 10 ? C : B));
				FrameTest.Test.TestTrue(TEXT("Capture stays sampled"), State.bCanSample);
				return false;
			}
			if (FrameTest.Frame == 20)
			{
				FrameTest.World.DestroyLight(B);
			}
			// No light: the capture does not run, later frames still render.
			const FSkyLightRenderState State = FrameTest.RenderAndRead();
			CheckSlice(FrameTest, Model, State);
			FrameTest.Test.TestFalse(TEXT("No light"), State.HasLight());
			FrameTest.Test.TestFalse(TEXT("No light: capture not sampled"), State.bCanSample);
			return FrameTest.Frame >= 23;
		});
	return true;
}

// The cached "real time capture" flag drives a static draw list rebuild. It lags one scene update behind the first capture only.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightStaticDrawListFlagsTest, "Consumers.StaticDrawListFlags")
bool FSkyLightStaticDrawListFlagsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunFrameTest(*this, [Light = static_cast<USkyLightComponent*>(nullptr), bBasePassWithoutLight = false](FFrameTest& FrameTest) mutable
		{
			FAutomationTestBase& Test = FrameTest.Test;
			switch (FrameTest.Frame)
			{
			case 0:
				FrameTest.World.SpawnSky();
				bBasePassWithoutLight = FrameTest.RenderAndRead().bCachedShouldRenderSkylightInBasePass;
				return false;
			case 1:
			{
				Light = FrameTest.World.SpawnRealTimeLight();
				const FSkyLightRenderState State = FrameTest.RenderAndRead();
				Test.TestFalse(TEXT("First enable: cached flag still off"), State.bCachedSkyLightRealTimeCapture);
				if (State.bCachedShouldRenderSkylightInBasePass == bBasePassWithoutLight)
				{
					Test.AddInfo(TEXT("Sky light is not rendered in the base pass on this platform: base pass flag not exercised."));
				}
				return false;
			}
			case 2:
				Test.TestTrue(TEXT("First enable: cached flag on one update later"), FrameTest.RenderAndRead().bCachedSkyLightRealTimeCapture);
				return false;
			case 3:
				Light->SetVisibility(false); //-V522 Spawned on an earlier frame
				Test.TestFalse(TEXT("Disable: cached flag off in the same update"), FrameTest.RenderAndRead().bCachedSkyLightRealTimeCapture);
				Test.TestEqual(TEXT("Disable: base pass flag in the same update"), FrameTest.World.ReadState(/*bUpdateScene=*/false).bCachedShouldRenderSkylightInBasePass, bBasePassWithoutLight);
				return false;
			default:
				Light->SetVisibility(true);
				Test.TestTrue(TEXT("Re-enable: cached flag on in the same update"), FrameTest.RenderAndRead().bCachedSkyLightRealTimeCapture);
				return true;
			}
		});
	return true;
}

// Sliced capture: the irradiance buffer is rewritten at the last state, one frame before the convolved cube flips.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightSliceIrradianceTest, "RealTime.IrradianceBeforeFlip")
bool FSkyLightSliceIrradianceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunFrameTest(*this, [Model = FSliceModel(), Reference = TArray<FVector4f>()](FFrameTest& FrameTest) mutable
		{
			FAutomationTestBase& Test = FrameTest.Test;
			// Mobile does not render the atmosphere into the capture: without a sky dome mesh it is black, and so is its irradiance.
			if (FrameTest.World.GetWorld()->Scene->GetFeatureLevel() <= ERHIFeatureLevel::ES3_1)
			{
				Test.AddInfo(TEXT("Skipped: the real time capture has no sky to capture on the mobile renderer."));
				return true;
			}
			if (FrameTest.Frame == 0)
			{
				FrameTest.World.SpawnSky();
				FrameTest.World.SpawnRealTimeLight();
			}
			if (FrameTest.Frame == 2)
			{
				FrameTest.World.RotateSun(FRotator(-5.0, 90.0, 0.0));
			}
			RenderAndCheckSlice(FrameTest, Model);
			const TArray<FVector4f> Buffer = FrameTest.World.ReadSkyIrradianceBuffer();
			// The first three entries hold the L0 and L1 terms; a later entry carries a constant.
			const bool bHasIrradiance = Buffer.Num() > 2 && !(Buffer[0].Equals(FVector4f::Zero()) && Buffer[1].Equals(FVector4f::Zero()) && Buffer[2].Equals(FVector4f::Zero()));
			if (FrameTest.Frame == 1)
			{
				Reference = Buffer;
				Test.TestTrue(TEXT("Full capture wrote a non-zero irradiance"), bHasIrradiance);
				return false;
			}
			if (FrameTest.Frame < 2 || Model.NumFlips > 0)
			{
				return Model.NumFlips > 0;
			}
			if (Model.State < 11)
			{
				Test.TestTrue(FString::Printf(TEXT("State %d: irradiance unchanged"), Model.State), IsNearlyEqual(Buffer, Reference, 0.0f));
			}
			else
			{
				Test.TestTrue(TEXT("State 11: irradiance still non-zero"), bHasIrradiance && Buffer.Num() == Reference.Num());
				Test.TestFalse(TEXT("State 11: irradiance follows the sun, before the flip"), IsNearlyEqual(Buffer, Reference, 1.e-4f));
			}
			return false;
		});
	return true;
}

// The buffer behind View.SkyIrradianceEnvironmentMap for a game thread captured light.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightIrradianceBufferTest, "Consumers.IrradianceBuffer")
bool FSkyLightIrradianceBufferTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunFrameTest(*this, [Light = static_cast<USkyLightComponent*>(nullptr)](FFrameTest& FrameTest) mutable
		{
			FAutomationTestBase& Test = FrameTest.Test;
			auto TestBuffer = [&FrameTest, &Test, &Light](const TCHAR* What)
			{
				// The frame is the first scene update after the game thread change.
				const FSkyLightRenderState State = FrameTest.RenderAndRead();
				Test.TestTrue(FString::Printf(TEXT("%s: active light"), What), State.ActiveComponent == Light);
				TArray<FVector4f> Expected = MakeZeroSkyIrradiance();
				if (State.HasLight())
				{
					Expected = PackSkyIrradiance(State.Light.IrradianceEnvironmentMap, State.Light.AverageBrightness);
				}
				const TArray<FVector4f> Actual = FrameTest.World.ReadSkyIrradianceBuffer();
				if (!IsNearlyEqual(Actual, Expected))
				{
					FString Message = FString::Printf(TEXT("%s: buffer (%d) differs from the capture:"), What, Actual.Num());
					for (int32 Index = 0; Index < FMath::Min(Actual.Num(), Expected.Num()); ++Index)
					{
						Message += FString::Printf(TEXT(" [%d] %s / %s"), Index, *Actual[Index].ToString(), *Expected[Index].ToString());
					}
					Test.AddError(Message);
				}
				return Expected;
			};
			switch (FrameTest.Frame)
			{
			case 0:
				Light = FrameTest.World.SpawnCubemapLight(LoadGrayCubemap(0));
				FrameTest.World.TickCaptures();
				TestBuffer(TEXT("Captured light"));
				return false;
			case 1:
			{
				const TArray<FVector4f> Before = FrameTest.World.ReadSkyIrradianceBuffer();
				Light->SetIntensity(5.0f); //-V522 Spawned on an earlier frame
				Light->SetLightColor(FLinearColor::Red);
				Light->SetLowerHemisphereColor(FLinearColor::Green);
				Test.TestTrue(TEXT("Color setters leave the buffer alone"), IsNearlyEqual(TestBuffer(TEXT("Color setters")), Before, 0.0f));
				return false;
			}
			case 2:
			{
				const TArray<FVector4f> Before = FrameTest.World.ReadSkyIrradianceBuffer();
				Light->SetCubemap(LoadGrayCubemap(2));
				FrameTest.World.TickCaptures();
				Test.TestFalse(TEXT("Cubemap swap changes the buffer"), IsNearlyEqual(TestBuffer(TEXT("Cubemap swap")), Before));
				return false;
			}
			case 3:
				Light->SetCubemapBlend(LoadGrayCubemap(2), LoadGrayCubemap(0), 0.5f);
				FrameTest.World.TickCaptures();
				TestBuffer(TEXT("Blend"));
				Test.TestEqual(TEXT("Blend reached the renderer"), FrameTest.World.ReadState(/*bUpdateScene=*/false).Light.BlendFraction, 0.5f);
				return false;
			default:
				FrameTest.World.DestroyLight(Light);
				Light = nullptr;
				// TestBuffer takes its expectation from the renderer's light: a light still there would not be zero.
				Test.TestTrue(TEXT("No light: zeroed in the same update"), IsNearlyEqual(TestBuffer(TEXT("No light")), MakeZeroSkyIrradiance(), 0.0f));
				return true;
			}
		});
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightLumenTest, "Consumers.Lumen")
bool FSkyLightLumenTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunFrameTest(*this, [Light = static_cast<USkyLightComponent*>(nullptr)](FFrameTest& FrameTest) mutable
		{
			FAutomationTestBase& Test = FrameTest.Test;
			const FRenderFrameOptions Lumen{ .bLumen = true };
			switch (FrameTest.Frame)
			{
			case 0:
				FrameTest.World.SpawnSphere();
				Light = FrameTest.World.SpawnCapturedLight(1);
				FrameTest.RenderAndRead(Lumen);
				return false;
			case 1:
			{
				const FSkyLightRenderState State = FrameTest.RenderAndRead(Lumen);
				const IConsoleVariable* AllowLumen = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.DiffuseIndirect.Allow"));
				if (!State.bLumenSupported || (AllowLumen && AllowLumen->GetInt() == 0))
				{
					Test.AddInfo(TEXT("Skipped: Lumen is not supported on this platform or not allowed by r.Lumen.DiffuseIndirect.Allow."));
					return true;
				}
				Test.TestTrue(TEXT("Lumen sees the sky light"), State.bLumenSkyLightValid);
				Test.TestEqual(TEXT("Lumen sky light color"), State.LumenSkyLightColor, State.Light.SpecifiedCubemapColorScale);
				return false;
			}
			case 2:
			{
				Light->SetIntensity(8.0f); //-V522 Spawned on an earlier frame
				const FSkyLightRenderState State = FrameTest.RenderAndRead(Lumen);
				Test.TestEqual(TEXT("Lumen follows a color setter in the same update"), State.LumenSkyLightColor, State.Light.SpecifiedCubemapColorScale * 8.0f);
				return false;
			}
			default:
				FrameTest.World.DestroyLight(Light);
				Test.TestFalse(TEXT("Lumen sees the removal in the same update"), FrameTest.RenderAndRead(Lumen).bLumenSkyLightValid);
				return true;
			}
		});
	return true;
}

// End to end through the view uniforms and the base pass or reflection environment: a lit sphere, no other light.
IMPLEMENT_SKYLIGHT_TEST(FSkyLightLitSphereTest, "Consumers.LitSphere")
bool FSkyLightLitSphereTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	struct FResults
	{
		USkyLightComponent* Light = nullptr;
		FLinearColor None;
		FLinearColor Dark;
		FLinearColor Bright;
		FLinearColor Doubled;
	};
	RunFrameTest(*this, [Results = FResults()](FFrameTest& FrameTest) mutable
		{
			FAutomationTestBase& Test = FrameTest.Test;
			const FRenderFrameOptions Options{ .bAtmosphere = false };
			// Each condition is rendered twice: the first frame can still compile or stream the sphere.
			const int32 Condition = FrameTest.Frame / 2;
			if ((FrameTest.Frame % 2) == 0)
			{
				switch (Condition)
				{
				case 0:
					FrameTest.World.SpawnSphere();
					break;
				case 1:
					// No shadowing: distance field occlusion would depend on when the sphere's distance field finishes building.
					Results.Light = FrameTest.World.SpawnLight([](USkyLightComponent& Component)
						{
							Component.SetMobility(EComponentMobility::Movable);
							Component.SourceType = SLS_SpecifiedCubemap;
							Component.Cubemap = LoadGrayCubemap(0);
							Component.CubemapResolution = 32;
							Component.CastShadows = false;
						});
					FrameTest.World.TickCaptures();
					break;
				case 2:
					Results.Light->SetCubemap(LoadGrayCubemap(2));
					FrameTest.World.TickCaptures();
					break;
				case 3:
					Results.Light->SetIntensity(2.0f);
					break;
				default:
					Results.Light->SetLightColor(FLinearColor::Red);
					break;
				}
				FrameTest.World.RenderFrame(Options);
				return false;
			}
			FrameTest.World.RenderFrame(Options);
			const FLinearColor Color = FrameTest.World.ReadCenterColor();
			switch (Condition)
			{
			case 0:
				Results.None = Color;
				return false;
			case 1:
				Results.Dark = Color;
				return false;
			case 2:
				Results.Bright = Color;
				Test.TestTrue(FString::Printf(TEXT("Luminance none %f < dark %f < light %f"), Results.None.GetLuminance(), Results.Dark.GetLuminance(), Results.Bright.GetLuminance()),
					Results.None.GetLuminance() < Results.Dark.GetLuminance() && Results.Dark.GetLuminance() < Results.Bright.GetLuminance());
				return false;
			case 3:
			{
				Results.Doubled = Color;
				const float Ratio = (Color.GetLuminance() - Results.None.GetLuminance()) / FMath::Max(Results.Bright.GetLuminance() - Results.None.GetLuminance(), UE_SMALL_NUMBER);
				Test.TestTrue(FString::Printf(TEXT("Intensity x2 scales the lighting: x%f"), Ratio), FMath::IsNearlyEqual(Ratio, 2.0f, 0.2f));
				return false;
			}
			default:
				Test.TestTrue(FString::Printf(TEXT("Red light: green %f drops from %f"), Color.G - Results.None.G, Results.Doubled.G - Results.None.G), (Color.G - Results.None.G) < 0.25f * (Results.Doubled.G - Results.None.G));
				Test.TestTrue(TEXT("Red light: red stays"), (Color.R - Results.None.R) > 0.5f * (Results.Doubled.R - Results.None.R));
				return true;
			}
		});
	return true;
}

IMPLEMENT_SKYLIGHT_TEST(FSkyLightPathTracerInvalidationTest, "Consumers.PathTracerInvalidation")
bool FSkyLightPathTracerInvalidationTest::RunTest(const FString& Parameters)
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
#if !RHI_RAYTRACING
	AddInfo(TEXT("Skipped: the invalidation counter only exists with ray tracing."));
	return true;
#else
	USkyLightComponent* A = TestWorld.SpawnCapturedLight(0);
	const uint32 OneLight = TestWorld.ReadState().PathTracingInvalidationCounter;
	// A real-time light gets its proxy without a capture: nothing is removed, so only the add can invalidate.
	USkyLightComponent* B = TestWorld.SpawnRealTimeLight();
	TestWorld.PumpScene();
	const uint32 TwoLights = TestWorld.ReadState().PathTracingInvalidationCounter;
	TestTrue(TEXT("Create invalidates"), TwoLights != OneLight);
	TestWorld.DestroyLight(A);
	TestWorld.PumpScene();
	const uint32 NonActiveRemoved = TestWorld.ReadState().PathTracingInvalidationCounter;
	TestTrue(TEXT("Delete of the non-active light invalidates"), NonActiveRemoved != TwoLights);
	TestWorld.DestroyLight(B);
	TestWorld.PumpScene();
	TestTrue(TEXT("Delete of the active light invalidates"), TestWorld.ReadState().PathTracingInvalidationCounter != NonActiveRemoved);
	return true;
#endif
}

#endif // WITH_DEV_AUTOMATION_TESTS
