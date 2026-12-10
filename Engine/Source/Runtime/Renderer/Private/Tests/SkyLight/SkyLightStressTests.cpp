// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SkyLightComponent.h"
#include "Engine/TextureCube.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "SkyLightTestUtils.h"

namespace UE::Renderer::Private::SkyLightTests
{

/** Random walk over the sky light API, checked against a reference model after every frame. */
class FSkyLightWalk
{
public:
	FSkyLightWalk(int32 InSeed, int32 InNumSteps, int32 InMaxOpsPerStep)
		: Random(InSeed)
		, Seed(InSeed)
		, NumSteps(InNumSteps)
		, MaxOpsPerStep(InMaxOpsPerStep)
	{
	}

	bool Step(FFrameTest& FrameTest)
	{
		if (StepIndex == 0)
		{
			for (int32 GrayIndex = 0; GrayIndex < NumGrays; ++GrayIndex)
			{
				USkyLightComponent* Light = FrameTest.World.SpawnCapturedLight(GrayIndex);
				GrayBrightness[GrayIndex] = FrameTest.World.ReadState().Light.AverageBrightness;
				FrameTest.World.DestroyLight(Light);
				FrameTest.World.PumpScene();
			}
			if (!(GrayBrightness[0] < GrayBrightness[1] && GrayBrightness[1] < GrayBrightness[2]))
			{
				FrameTest.Test.AddError(FString::Printf(TEXT("Gray captures are not ordered: %f, %f, %f"), GrayBrightness[0], GrayBrightness[1], GrayBrightness[2]));
				return true;
			}
			// The scene keeps its slicing state from a previous walk.
			SyncSliceModel(FrameTest.World.ReadState());
		}

		const int32 NumOps = Random.RandRange(1, MaxOpsPerStep);
		FString Ops;
		int32 NumOrderOps = 0;
		for (int32 OpIndex = 0; OpIndex < NumOps; ++OpIndex)
		{
			const FString Op = ApplyRandomOp(FrameTest.World);
			if (!Op.IsEmpty())
			{
				NumOrderOps += bLastOpKeepsOrder ? 0 : 1;
				Ops += FString::Printf(TEXT("%d:%s"), LastSlotIndex, *Op);
			}
		}
		// Several operations can cancel each other before the renderer sees them (dirty then destroy), which the model does not track.
		// Setters and moves never change which lights are registered.
		NumRecreates += FMath::Max(0, NumOrderOps - 1);
		FrameTest.World.TickCaptures();
		const FSkyLightRenderState State = FrameTest.RenderAndRead();
		const bool bPassed = Check(State);
		History[StepIndex % NumHistory] = FString::Printf(TEXT("[%d: %s-> %s frame %u]"), StepIndex, *Ops, *SliceToString(State), State.FrameNumberRenderThread);
		if (!bPassed)
		{
			FString Recent;
			for (int32 Index = 1; Index <= NumHistory; ++Index)
			{
				Recent += History[(StepIndex + Index) % NumHistory];
			}
			FrameTest.Test.AddError(FString::Printf(TEXT("Seed %d step %d: %s. Recent steps: %s"), Seed, StepIndex, *Error, *Recent));
		}
		if (bPassed && ++StepIndex < NumSteps)
		{
			return false;
		}
		for (FSlot& Slot : Slots)
		{
			if (Slot.Light)
			{
				FrameTest.World.DestroyLight(Slot.Light);
			}
		}
		FrameTest.World.PumpScene();
		return true;
	}

private:
	static constexpr int32 NumSlots = 3;
	static constexpr int32 NumGrays = 3;

	struct FSlot
	{
		USkyLightComponent* Light = nullptr;
		bool bRealTime = false;
		bool bVisible = false;
		/** Order in which the renderer got this light's current proxy; 0 when it has none. */
		uint64 EnableOrder = 0;
		int32 CapturedGray = 0;
		float IndirectLightingIntensity = 1.0f;
		FVector Location = FVector::ZeroVector;
		/** Its render state is re-created at the end of the frame, if it is still there and visible. */
		bool bPendingRecreate = false;
		/** Captured light not captured yet: USkyLightComponent::CreateSceneProxy returns null without a processed texture. */
		bool bAwaitingCapture = false;
		/** A capture is queued: TickCaptures processes it (visible or not) and re-creates the render state. A GC does not. */
		bool bRecreateOnCapture = false;
	};

	/** The renderer gets a new proxy for this light if it is visible: it becomes the active one and the time slicing restarts. */
	void Recreate(FSlot& Slot, bool bImmediate = false)
	{
		++NumRecreates;
		if (Slot.bAwaitingCapture)
		{
			// No proxy before the first capture, however the render state is re-created.
			Slot.EnableOrder = 0;
			Slot.bRecreateOnCapture = true;
			return;
		}
		Slot.EnableOrder = Slot.bVisible ? ++NextEnableOrder : 0;
		Slot.bPendingRecreate = !bImmediate;
		bRestartSlicing |= bImmediate && Slot.bVisible;
	}

	/** End-of-frame updates ran: every new proxy restarts the slicing, whatever the order they were created in. Captures only run in the capture tick. */
	void ApplyPendingRecreates(bool bCaptureTick)
	{
		for (FSlot& Slot : Slots)
		{
			bRestartSlicing |= Slot.bPendingRecreate && Slot.bVisible;
			Slot.bPendingRecreate = false;
			if (bCaptureTick && Slot.bRecreateOnCapture)
			{
				Slot.bAwaitingCapture = false;
				Slot.bRecreateOnCapture = false;
				Slot.EnableOrder = Slot.bVisible ? ++NextEnableOrder : 0;
				bRestartSlicing |= Slot.bVisible;
			}
		}
	}

	FString ApplyRandomOp(FSkyLightTestWorld& World)
	{
		LastSlotIndex = Random.RandRange(0, NumSlots - 1);
		bLastOpKeepsOrder = false;
		FSlot& Slot = Slots[LastSlotIndex];
		if (!Slot.Light)
		{
			Slot = FSlot();
			Slot.bRealTime = Random.RandRange(0, 1) == 1;
			Slot.bVisible = true;
			Slot.CapturedGray = Random.RandRange(0, NumGrays - 1);
			Slot.Light = Slot.bRealTime ? World.SpawnRealTimeLight() : World.SpawnCubemapLight(LoadGrayCubemap(Slot.CapturedGray));
			Slot.bAwaitingCapture = !Slot.bRealTime;
			Recreate(Slot);
			return TEXT("spawn ");
		}
		switch (Random.RandRange(0, 8))
		{
		case 0:
			World.DestroyLight(Slot.Light);
			Slot = FSlot();
			return TEXT("destroy ");
		case 1:
			Slot.bVisible = !Slot.bVisible;
			Slot.Light->SetVisibility(Slot.bVisible);
			Recreate(Slot);
			return TEXT("visibility ");
		case 2:
			Slot.IndirectLightingIntensity = float(Random.RandRange(1, 100));
			Slot.Light->SetIndirectLightingIntensity(Slot.IndirectLightingIntensity);
			bLastOpKeepsOrder = true;
			return TEXT("setter ");
		case 3:
			Slot.Location = FVector(Random.RandRange(-1000, 1000));
			Slot.Light->GetOwner()->SetActorLocation(Slot.Location);
			bLastOpKeepsOrder = true;
			return TEXT("move ");
		case 4:
			Slot.Light->MarkRenderStateDirty();
			Recreate(Slot);
			return TEXT("dirty ");
		case 5:
			if (!Slot.bRealTime && Slot.bVisible)
			{
				// Hidden lights ignore capture requests.
				Slot.CapturedGray = (Slot.CapturedGray + Random.RandRange(1, NumGrays - 1)) % NumGrays;
				Slot.Light->SetCubemap(LoadGrayCubemap(Slot.CapturedGray));
				Recreate(Slot);
				// SetCubemap also queues a capture, which re-creates the render state once more in TickCaptures.
				Slot.bRecreateOnCapture = true;
				++NumRecreates;
				return TEXT("cubemap ");
			}
			return TEXT("");
		case 6:
			if (!Slot.bRealTime && Slot.bVisible)
			{
				Slot.Light->RecaptureSky();
				// Only queues a capture: the render state is not dirtied before TickCaptures, so a GC does not re-create it.
				Slot.bRecreateOnCapture = true;
				++NumRecreates;
				return TEXT("recapture ");
			}
			return TEXT("");
		case 7:
			// A garbage collection applies the pending end-of-frame updates: a light dirtied before it and hidden after it still got a proxy.
			// Queued captures are not processed by it.
			World.CollectGarbage();
			ApplyPendingRecreates(/*bCaptureTick=*/false);
			return TEXT("gc ");
		default:
			Slot.Light->ReregisterComponent();
			Recreate(Slot, /*bImmediate=*/true);
			return TEXT("reregister ");
		}
	}

	bool Check(const FSkyLightRenderState& State)
	{
		ApplyPendingRecreates(/*bCaptureTick=*/true);
		if (bRestartSlicing)
		{
			SliceModel.Reset();
			bRestartSlicing = false;
		}

		const FSlot* Expected = nullptr;
		bool bTopIsUnique = true;
		bool bAnyEnabled = false;
		for (const FSlot& Slot : Slots)
		{
			if (Slot.EnableOrder == 0)
			{
				continue;
			}
			bAnyEnabled = true;
			if (!Expected || Slot.EnableOrder > Expected->EnableOrder)
			{
				Expected = &Slot;
				bTopIsUnique = true;
			}
			else if (Slot.EnableOrder == Expected->EnableOrder)
			{
				bTopIsUnique = false;
			}
		}
		// With several re-creates in one frame, their order within the end-of-frame update is not modeled.
		const bool bOrderKnown = NumRecreates <= 1 && bTopIsUnique;
		NumRecreates = 0;
		if (!bOrderKnown)
		{
			Expected = nullptr;
			for (const FSlot& Slot : Slots)
			{
				if (Slot.EnableOrder > 0 && Slot.Light == State.ActiveComponent)
				{
					Expected = &Slot;
				}
			}
			if (State.HasLight() ? Expected == nullptr : bAnyEnabled)
			{
				Error = TEXT("active light is not one of the enabled lights");
				return false;
			}
			// Re-base on what the renderer chose; the order of the others stays unknown (a tie).
			const uint64 TopOrder = ++NextEnableOrder;
			for (FSlot& Slot : Slots)
			{
				if (Slot.EnableOrder > 0)
				{
					Slot.EnableOrder = (&Slot == Expected) ? TopOrder : 1;
				}
			}
		}
		else if ((Expected ? Expected->Light : nullptr) != State.ActiveComponent)
		{
			Error = TEXT("wrong active light");
			return false;
		}

		if (Expected)
		{
			const FSkyLightSnapshot& Proxy = State.Light;
			if (Proxy.IndirectLightingIntensity != Expected->IndirectLightingIntensity || Proxy.CapturePosition != Expected->Location || Proxy.bRealTimeCaptureEnabled != Expected->bRealTime)
			{
				Error = TEXT("active light fields");
				return false;
			}
			if (!Expected->bRealTime && (State.Texture == nullptr || State.TextureNumMips == 0 || !FMath::IsNearlyEqual(Proxy.AverageBrightness, GrayBrightness[Expected->CapturedGray], 1.e-4f)))
			{
				Error = FString::Printf(TEXT("captured light texture or brightness %f, expected %f"), Proxy.AverageBrightness, GrayBrightness[Expected->CapturedGray]);
				return false;
			}
			if (Expected->bRealTime)
			{
				SliceModel.RenderFrame(2);
			}
		}
		if (!SliceModel.Matches(State))
		{
			Error = FString::Printf(TEXT("slicing: expected %s, got %s; active %s, frame %u;"), *SliceModel.ToString(), *SliceToString(State),
				Expected ? (Expected->bRealTime ? TEXT("real time") : TEXT("captured")) : TEXT("none"), State.FrameNumberRenderThread);
			for (const FSlot& Slot : Slots)
			{
				Error += FString::Printf(TEXT(" [%s%s order %llu%s]"), Slot.Light ? (Slot.bRealTime ? TEXT("real time") : TEXT("captured")) : TEXT("empty"),
					Slot.bVisible ? TEXT(" visible") : TEXT(""), Slot.EnableOrder, &Slot == Expected ? TEXT(" active") : TEXT(""));
			}
			return false;
		}
		return true;
	}

	void SyncSliceModel(const FSkyLightRenderState& State)
	{
		SliceModel.FirstFrameState = State.FirstFrameState;
		SliceModel.State = State.SliceState;
		SliceModel.SubStep = State.SliceSubStep;
		SliceModel.ReadyIndex = State.ReadyIndex;
	}

	FRandomStream Random;
	int32 Seed;
	int32 NumSteps;
	int32 MaxOpsPerStep;
	FSlot Slots[NumSlots];
	float GrayBrightness[NumGrays] = {};
	uint64 NextEnableOrder = 0;
	int32 NumRecreates = 0;
	bool bRestartSlicing = false;
	int32 LastSlotIndex = 0;
	/** The last applied operation was a setter or a move. */
	bool bLastOpKeepsOrder = false;
	FSliceModel SliceModel;
	FString Error;
	static constexpr int32 NumHistory = 6;
	FString History[NumHistory];
	int32 StepIndex = 0;
};

/** Runs the walks one after the other in one world: frame tests queued side by side would share the pinned cvars. */
static void RunWalks(FAutomationTestBase& Test, TArray<FSkyLightWalk> Walks)
{
	RunFrameTest(Test, [Walks = MoveTemp(Walks), WalkIndex = 0](FFrameTest& FrameTest) mutable
		{
			if (FrameTest.Frame == 0)
			{
				FrameTest.World.SpawnSky();
			}
			if (Walks[WalkIndex].Step(FrameTest))
			{
				++WalkIndex;
			}
			return WalkIndex >= Walks.Num();
		});
}

} // namespace UE::Renderer::Private::SkyLightTests

IMPLEMENT_SKYLIGHT_TEST(FSkyLightStressWalkTest, "Stress.Walk")
bool FSkyLightStressWalkTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	RunWalks(*this, { FSkyLightWalk(/*Seed=*/1, /*NumSteps=*/400, /*MaxOpsPerStep=*/1), FSkyLightWalk(/*Seed=*/2, /*NumSteps=*/400, /*MaxOpsPerStep=*/8) });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkyLightStressSoakTest, "System.Renderer.SkyLight.Stress.Soak", EAutomationTestFlags::EditorContext | EAutomationTestFlags::StressFilter | EAutomationTestFlags::NonNullRHI)
bool FSkyLightStressSoakTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::SkyLightTests;
	TArray<FSkyLightWalk> Walks;
	for (int32 Seed = 10; Seed < 20; ++Seed)
	{
		Walks.Emplace(Seed, /*NumSteps=*/5000, /*MaxOpsPerStep=*/(Seed % 2) ? 8 : 1);
	}
	RunWalks(*this, MoveTemp(Walks));
	return true;
}

// Reports timings, never fails on them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkyLightBenchmarkTest, "System.Renderer.SkyLight.Benchmark", EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter | EAutomationTestFlags::NonNullRHI)
bool FSkyLightBenchmarkTest::RunTest(const FString& Parameters)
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

	constexpr int32 NumUpdates = 10000;
	double SetterSeconds = 0.0;
	double PumpSeconds = 0.0;
	for (int32 Index = 0; Index < NumUpdates; ++Index)
	{
		const double Start = FPlatformTime::Seconds();
		Light->SetIndirectLightingIntensity(float(Index + 2));
		const double AfterSetter = FPlatformTime::Seconds();
		TestWorld.PumpScene();
		SetterSeconds += AfterSetter - Start;
		PumpSeconds += FPlatformTime::Seconds() - AfterSetter;
	}
	AddInfo(FString::Printf(TEXT("Setter: %.3f us game thread per call; %.1f us per scene update and flush (%d updates)"), SetterSeconds * 1.e6 / NumUpdates, PumpSeconds * 1.e6 / NumUpdates, NumUpdates));
	TestEqual(TEXT("Last update reached the renderer"), TestWorld.ReadState().Light.IndirectLightingIntensity, float(NumUpdates + 1));

	constexpr int32 NumRecaptures = 200;
	// The light starts on gray 0: the first SetCubemap must change it to queue a capture.
	UTextureCube* Cubemaps[2] = { LoadGrayCubemap(2), LoadGrayCubemap(0) };
	const double Start = FPlatformTime::Seconds();
	for (int32 Index = 0; Index < NumRecaptures; ++Index)
	{
		Light->SetCubemap(Cubemaps[Index % 2]);
		TestWorld.CaptureAndPump();
	}
	AddInfo(FString::Printf(TEXT("Recapture: %.2f ms from request to renderer-visible (%d captures, 32x32)"), (FPlatformTime::Seconds() - Start) * 1.e3 / NumRecaptures, NumRecaptures));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
