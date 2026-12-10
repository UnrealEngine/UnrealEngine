// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "RenderingThread.h"
#include "TextureModel.h"
#include "TextureSynthesisTestUtils.h"

/**
 * Tests of the texture request that runs off the game thread (FTextureModel::StartTexture and FinishTexture). They
 * render, so they need a real RHI (not -nullrhi). The requests are waited for with latent commands, one check per frame,
 * so that the editor keeps ticking while the GPU works.
 */
namespace UE::TextureSynthesis::Tests
{
	/**
	 * A generous bound of the game-thread time of a started request, for its start and for its finish. They take well
	 * under 5 ms on an idle machine (logged with each run); the bound only catches a request that blocks for the GPU
	 * work, which takes 40 ms and more. Checked by the PerfFilter test only, so that a loaded agent does not fail the
	 * functional test.
	 */
	static constexpr double MaxGameThreadSeconds = 0.050;

	/** The longest wait for one started request. */
	static constexpr float RequestTimeoutSeconds = 60.0f;

	/** Counts the bytes that differ between A and B and finds the largest difference, so that a failure says how far apart the images are. */
	static int32 CountDifferentBytes(TConstArrayView<uint8> A, TConstArrayView<uint8> B, int32& OutMaxDifference)
	{
		OutMaxDifference = 0;
		int32 NumDifferent = 0;
		for (int32 Index = 0; Index < FMath::Min(A.Num(), B.Num()); ++Index)
		{
			const int32 Difference = FMath::Abs(int32(A[Index]) - int32(B[Index]));
			if (Difference > 0)
			{
				++NumDifferent;
				OutMaxDifference = FMath::Max(OutMaxDifference, Difference);
			}
		}
		return NumDifferent;
	}

	/** The state of RunAsyncRequests, shared by its latent steps. */
	struct FAsyncRequestsRun : public TSharedFromThis<FAsyncRequestsRun>
	{
		FAutomationTestBase* Test = nullptr;
		bool bCheckGameThreadTime = false;
		FHeadMesh Head;
		FTextureModel Started;
		FTextureModel Blocking;
		FSynthesizeParams Params;
		TArray<FVector3f> Moved;

		/** Two requests: the first bakes the head maps, the second reuses them. */
		static constexpr int32 HFIndices[] = {94, 19};

		/** Starts request Index (or the head-change request after the last one) and waits for it on later frames. */
		void StartRequest(int32 Index)
		{
			if (Index == UE_ARRAY_COUNT(HFIndices))
			{
				StartHeadChangeRequest();
				return;
			}
			Params.HFIndex = HFIndices[Index];
			FString Error;
			const double StartTime = FPlatformTime::Seconds();
			const TSharedPtr<FTextureRequestTask> Task = Started.StartTexture(Params, Error);
			const double StartSeconds = FPlatformTime::Seconds() - StartTime;
			if (!Test->TestTrue(FString::Printf(TEXT("StartTexture: %s"), *Error), Task.IsValid()))
			{
				return;
			}
			// Without a rendering thread (-onethread) StartTexture blocks, so the game thread never waits for its own task.
			if (!GIsThreadedRendering)
			{
				Test->TestTrue(TEXT("Without a rendering thread the started request is done when StartTexture returns"), Task->IsDone());
			}
			const TSharedRef<FAsyncRequestsRun> This = AsShared();
			ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand([This, Task, Index, StartSeconds]()
			{
				if (!Task->IsDone())
				{
					return false;
				}
				This->CheckRequest(*Task, Index, StartSeconds);
				return true;
			}, [This]()
			{
				This->Test->AddError(FString::Printf(TEXT("The started request did not complete within %.0f s."), RequestTimeoutSeconds));
				return true;
			}, RequestTimeoutSeconds));
		}

		/** Finishes request Index and compares it with GetTexture's; then starts the next one. */
		void CheckRequest(FTextureRequestTask& Task, int32 Index, double StartSeconds)
		{
			FString Error;
			FImage Image;
			const double FinishTime = FPlatformTime::Seconds();
			const bool bFinished = Started.FinishTexture(Task, Image, Error);
			const double FinishSeconds = FPlatformTime::Seconds() - FinishTime;
			if (!Test->TestTrue(FString::Printf(TEXT("FinishTexture: %s"), *Error), bFinished))
			{
				return;
			}
			const bool bBakes = Index == 0;
			const double TotalSeconds = Started.GetLastRequestTimings().TotalSeconds;
			TArray<FColor> Expected;
			Expected.SetNumUninitialized(Params.Resolution.X * Params.Resolution.Y);
			if (!TestTrueWithError(*Test, TEXT("GetTexture"), Blocking.GetTexture(Expected, Params, Error), Error))
			{
				return;
			}
			const FString Case = bBakes ? TEXT("with the bake") : TEXT("without a bake");
			Test->AddInfo(FString::Printf(TEXT("TSAsync request %s, HF %d: game thread %.3f ms (start %.3f, finish %.3f), whole request %.1f ms; blocking GetTexture %.1f ms"),
				*Case, Params.HFIndex, (StartSeconds + FinishSeconds) * 1000.0, StartSeconds * 1000.0, FinishSeconds * 1000.0, TotalSeconds * 1000.0,
				Blocking.GetLastRequestTimings().TotalSeconds * 1000.0));
			if (!GIsThreadedRendering)
			{
				Test->AddInfo(FString::Printf(TEXT("Rendering is not threaded: StartTexture %s blocked for the whole request (%.1f ms)"), *Case, StartSeconds * 1000.0));
			}
			else if (bCheckGameThreadTime)
			{
				Test->TestTrue(FString::Printf(TEXT("StartTexture %s takes at most %.0f ms on the game thread (%.3f ms)"), *Case, MaxGameThreadSeconds * 1000.0,
					StartSeconds * 1000.0), StartSeconds <= MaxGameThreadSeconds);
			}
			if (bCheckGameThreadTime)
			{
				Test->TestTrue(FString::Printf(TEXT("FinishTexture %s takes at most %.0f ms on the game thread (%.3f ms)"), *Case, MaxGameThreadSeconds * 1000.0,
					FinishSeconds * 1000.0), FinishSeconds <= MaxGameThreadSeconds);
			}
			Test->TestEqual(FString::Printf(TEXT("The started request %s reports the bake"), *Case), Started.GetLastRequestReport().bBakedHeadMaps, bBakes);
			Test->TestEqual(TEXT("The image has the texture size"), FIntPoint(Image.SizeX, Image.SizeY), Params.Resolution);
			const TConstArrayView<uint8> ExpectedBytes(reinterpret_cast<const uint8*>(Expected.GetData()), Expected.Num() * Expected.GetTypeSize());
			int32 MaxDifference = 0;
			const int32 NumDifferent = CountDifferentBytes(Image.RawData, ExpectedBytes, MaxDifference);
			Test->TestTrue(FString::Printf(TEXT("The started request %s gives the pixels of GetTexture (%d of %d bytes differ, by %d at most)"), *Case, NumDifferent,
				ExpectedBytes.Num(), MaxDifference), Image.RawData.Num() == ExpectedBytes.Num() && NumDifferent == 0);
			const TConstArrayView<uint8> StartedInput = Started.GetLastSynthesizedInput();
			const TConstArrayView<uint8> BlockingInput = Blocking.GetLastSynthesizedInput();
			Test->TestTrue(TEXT("The synthesized input equals GetTexture's"), StartedInput.Num() == BlockingInput.Num() && StartedInput.Num() > 0
				&& FMemory::Memcmp(StartedInput.GetData(), BlockingInput.GetData(), StartedInput.Num()) == 0);
			StartRequest(Index + 1);
		}

		/** A head change while a request bakes: the request completes for the head it started with, and its maps are not kept. */
		void StartHeadChangeRequest()
		{
			Test->TestEqual(TEXT("The started requests baked once"), Started.GetBakeCount(), 1);
			Test->TestTrue(TEXT("The started requests keep their head maps"), Started.AreHeadMapsCurrent());
			Moved = Head.Positions;
			for (FVector3f& Position : Moved)
			{
				Position.Z += 0.5f;
			}
			FHeadMeshView MovedView = Head.GetView();
			MovedView.Positions = Moved;
			FString Error;
			if (!TestTrueWithError(*Test, TEXT("UpdateHeadMesh"), Started.UpdateHeadMesh(MovedView, Error), Error))
			{
				return;
			}
			const TSharedPtr<FTextureRequestTask> Task = Started.StartTexture(Params, Error);
			if (!Test->TestTrue(FString::Printf(TEXT("StartTexture: %s"), *Error), Task.IsValid()))
			{
				return;
			}
			TestTrueWithError(*Test, TEXT("UpdateHeadMesh while the request runs"), Started.UpdateHeadMesh(Head.GetView(), Error), Error);
			const TSharedRef<FAsyncRequestsRun> This = AsShared();
			ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand([This, Task]()
			{
				if (!Task->IsDone())
				{
					return false;
				}
				FImage Image;
				FString FinishError;
				TestTrueWithError(*This->Test, TEXT("FinishTexture"), This->Started.FinishTexture(*Task, Image, FinishError), FinishError);
				This->Test->TestFalse(TEXT("The maps of the older head are not kept"), This->Started.AreHeadMapsCurrent());
				This->Test->TestEqual(TEXT("A bake that is not kept is not counted"), This->Started.GetBakeCount(), 1);
				This->Test->TestFalse(TEXT("A request finishes once"), This->Started.FinishTexture(*Task, Image, FinishError));
				return true;
			}, [This]()
			{
				This->Test->AddError(FString::Printf(TEXT("The request after the head change did not complete within %.0f s."), RequestTimeoutSeconds));
				return true;
			}, RequestTimeoutSeconds));
		}
	};

	/**
	 * Loads the two models and the head, then runs the requests of FAsyncRequestsRun on later frames. bCheckGameThreadTime
	 * fails the test when a start or a finish takes more than MaxGameThreadSeconds on the game thread.
	 */
	static bool RunAsyncRequests(FAutomationTestBase& Test, bool bCheckGameThreadTime)
	{
		const TSharedRef<FAsyncRequestsRun> Run = MakeShared<FAsyncRequestsRun>();
		Run->Test = &Test;
		Run->bCheckGameThreadTime = bCheckGameThreadTime;
		const ETestHeadResult HeadResult = LoadTestHead(Test, Run->Head);
		if (HeadResult != ETestHeadResult::Loaded)
		{
			return HeadResult == ETestHeadResult::Missing;
		}
		FString Error;
		if (!TestTrueWithError(Test, TEXT("Models load"), Run->Started.Load(FString(), Error) && Run->Blocking.Load(FString(), Error), Error)
			|| !TestTrueWithError(Test, TEXT("SetHeadMesh"), Run->Started.SetHeadMesh(Run->Head.GetView(), EHeadLayout::FNv1, Error)
				&& Run->Blocking.SetHeadMesh(Run->Head.GetView(), EHeadLayout::FNv1, Error), Error))
		{
			return false;
		}
		if (!Test.TestTrue(TEXT("Picker colors"), Run->Started.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, Run->Params.SkinColor, Error)
			&& Run->Started.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, Run->Params.LipColor, Error)))
		{
			return false;
		}
		Run->Params.Resolution = Run->Started.GetTextureSize();
		Run->StartRequest(0);
		return true;
	}
}

/**
 * A started request does not block the game thread: its start and its finish take a few milliseconds (logged; the
 * PerfFilter test TextureSynthesis.Perf.AsyncGameThreadTime bounds them), with and without a bake of the head maps,
 * while the bake, the CPU steps and the GPU work run on a task. Its pixels, report and head maps equal those of the
 * blocking GetTexture. A head change while it runs keeps its bake out of the model. Without a rendering thread
 * (-onethread) the start blocks instead and returns a request that is done, with the same results.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisAsyncRequestDoesNotBlockTest,
	"TextureSynthesis.Async.RequestDoesNotBlock", EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisAsyncRequestDoesNotBlockTest::RunTest(const FString& Parameters)
{
	return UE::TextureSynthesis::Tests::RunAsyncRequests(*this, /*bCheckGameThreadTime*/ false);
}

/**
 * The requests of TextureSynthesis.Async.RequestDoesNotBlock with the bound of their game-thread time: each start and
 * finish takes at most MaxGameThreadSeconds. A timing check, so a PerfFilter test.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisAsyncGameThreadTimeTest,
	"TextureSynthesis.Perf.AsyncGameThreadTime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::PerfFilter)

bool FTextureSynthesisAsyncGameThreadTimeTest::RunTest(const FString& Parameters)
{
	return UE::TextureSynthesis::Tests::RunAsyncRequests(*this, /*bCheckGameThreadTime*/ true);
}

#endif
