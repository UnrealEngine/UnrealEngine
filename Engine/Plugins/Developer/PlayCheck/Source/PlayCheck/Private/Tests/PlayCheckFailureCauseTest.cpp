// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Layout/SlateRect.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckCaptureTypes.h"
#include "PlayCheckLightingSettle.h"
#include "PlayCheckModule.h"
#include "PlayCheckMp4Encoder.h"
#include "PlayCheckRealtimeRecorder.h"
#include "PlayCheckSceneSnapshot.h"
#include "RHIGlobals.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

// A run that fails for want of frames or footage says why, in the result and in the manifest, without changing the
// failure reason callers compare; a run that only lost some frames counts them by reason; and a combined.mp4 written
// without a player's footage says which.
namespace PlayCheckFailureCauseTest
{
	constexpr EAutomationTestFlags EditorFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
	constexpr EAutomationTestFlags AnyContextFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	// A transient Game world registered as a world context with no game viewport, which is what a capture then films.
	class FScopedTestGameWorld
	{
	public:
		FScopedTestGameWorld()
		{
			check(GEngine);
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			check(World);
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			WorldContext.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
		}

		~FScopedTestGameWorld()
		{
			World->EndPlay(EEndPlayReason::Quit);
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}

		UWorld* Get() const { return World; }

	private:
		UWorld* World = nullptr;
	};

	FDisplayMetrics MakeTwoDisplays()
	{
		FDisplayMetrics Metrics;
		FMonitorInfo& Primary = Metrics.MonitorInfo.AddDefaulted_GetRef();
		Primary.Name = TEXT("LEFT");
		Primary.DisplayRect = FPlatformRect(0, 0, 1920, 1080);
		Primary.bIsPrimary = true;
		FMonitorInfo& Secondary = Metrics.MonitorInfo.AddDefaulted_GetRef();
		Secondary.Name = TEXT("RIGHT");
		Secondary.DisplayRect = FPlatformRect(1920, 0, 4480, 1440);
		Metrics.VirtualDisplayRect = FPlatformRect(0, 0, 4480, 1440);
		return Metrics;
	}

	// Whether a manager of the test's own can film PlayWorld (null for no play session at all): the module's manager is
	// idle, since a test's manager overrides the process-global throttle the module's run holds until it finishes, and no
	// other play world is live for the capture to film instead.
	bool CanFilm(FAutomationTestBase& Test, const UWorld* const PlayWorld)
	{
		const FPlayCheckBurstManager& ModuleManager = FPlayCheckModule::Get();
		if (!ModuleManager.IsIdle())
		{
			Test.AddError(FString::Printf(TEXT("a capture is in flight (token=%llu) -- run this with no capture running"),
				ModuleManager.GetActiveRunToken()));
			return false;
		}
		if (UE::PlayCheckScene::GetPlayWorld() != PlayWorld)
		{
			Test.AddError(TEXT("another play world is live, and the capture would film it -- run this with no PIE session open"));
			return false;
		}
		return true;
	}

	// Begins a run with no lighting settle, whose warm-up would hold while one ran. 0, with an error, when it does not begin.
	uint64 BeginRun(FAutomationTestBase& Test, FPlayCheckBurstManager& Manager, const FString& Tag, const bool bRealtime = false)
	{
		FPlayCheckBurstOptions Options;
		Options.bRealtime = bRealtime;
		Options.bSettleLighting = false;
		FString Error;
		const uint64 Token = Manager.Begin(Tag, Options, Error);
		Test.TestNotEqual(FString::Printf(TEXT("the run begins (%s)"), *Error), Token, uint64(0));
		return Token;
	}

	// Begins a run, films for a few ticks, ends it and ticks it to its result.
	bool FilmToResult(FAutomationTestBase& Test, FPlayCheckBurstManager& Manager, const FString& Tag, FPlayCheckBurstResult& OutResult)
	{
		const uint64 Token = BeginRun(Test, Manager, Tag);
		if (Token == 0)
		{
			return false;
		}
		constexpr int32 FilmingTicks = 4;
		for (int32 TickIndex = 0; TickIndex < FilmingTicks; ++TickIndex)
		{
			Manager.Tick(1.0f / 60.0f);
		}
		Test.TestTrue(TEXT("the end is taken"), Manager.RequestEnd(Token));
		const double DeadlineSeconds = FPlatformTime::Seconds() + 60.0;
		while (!Manager.HasResult(Token) && FPlatformTime::Seconds() < DeadlineSeconds)
		{
			Manager.Tick(1.0f / 60.0f);
			FPlatformProcess::Sleep(0.005f);
		}
		if (!Manager.HasResult(Token))
		{
			// Never leave a busy manager to the tests that follow.
			Test.AddError(TEXT("the run did not finish within 60 s -- aborting it"));
			Manager.AbortForShutdown();
		}
		return Test.TestTrue(TEXT("the run's result is served"), Manager.TryConsumeResult(Token, OutResult));
	}

	bool LoadManifest(FAutomationTestBase& Test, const FString& ManifestPath, TSharedPtr<FJsonObject>& OutManifest)
	{
		FString ManifestText;
		return Test.TestTrue(TEXT("the failed run wrote a manifest"), FFileHelper::LoadFileToString(ManifestText, *ManifestPath))
			&& Test.TestTrue(TEXT("which parses"),
				FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), OutManifest) && OutManifest.IsValid());
	}

	void DeleteCaptures(const FString& Tag)
	{
		IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Capture") / Tag), /*RequireExists=*/false, /*Tree=*/true);
	}
}

// A capture of a player with no game viewport fails as no_frames_delivered and names the missing viewport in the
// result, the client's share and its manifest, with each lost frame counted by reason.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckNoFramesCauseNoViewportTest,
	"PlayCheck.Capture.NoFramesCause.NoViewport", PlayCheckFailureCauseTest::EditorFlags)

bool FPlayCheckNoFramesCauseNoViewportTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckFailureCauseTest;
	const FScopedTestGameWorld TestWorld;
	if (!CanFilm(*this, TestWorld.Get()))
	{
		return false;
	}

	AddExpectedMessagePlain(TEXT("which has no game viewport"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("was not drawn"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	AddExpectedMessagePlain(TEXT("delivered no frames: the player has no game viewport"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("no frames delivered; skipping sheet composition"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("delivered no frames and no footage"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("reason=no_frames_delivered"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	const FString Tag = TEXT("playcheck_no_frames_cause_test");
	FPlayCheckBurstManager Manager;
	FPlayCheckBurstResult Result;
	if (!FilmToResult(*this, Manager, Tag, Result))
	{
		return false;
	}
	ON_SCOPE_EXIT { DeleteCaptures(Tag); };

	TestFalse(TEXT("the run failed"), Result.bSuccess);
	TestEqual(TEXT("the failure reason is the token callers compare"), Result.FailureReason, FString(TEXT("no_frames_delivered")));
	TestEqual(TEXT("no frame was delivered"), Result.FrameCount, 0);
	TestTrue(TEXT("frames were requested, and every one is missing"), Result.MissingFrameCount > 0);
	TestTrue(FString::Printf(TEXT("the cause names the missing viewport (%s)"), *Result.FailureCause), Result.FailureCause.Contains(TEXT("no game viewport")));
	TestEqual(TEXT("the cause names NullRHI exactly when the RHI is NullRHI"), Result.FailureCause.Contains(TEXT("NullRHI")), GUsingNullRHI);
	TestEqual(TEXT("the lost frames are all counted as not drawn"), Result.MissingFrameReasons.FindRef(TEXT("not_drawn")), Result.MissingFrameCount);
	TestEqual(TEXT("and under no other reason"), Result.MissingFrameReasons.Num(), 1);
	// The suppression outlives the play session that went over budget, so an earlier one in this editor can have left it set.
	TestEqual(TEXT("the result says whether the lighting recipe is suppressed"), Result.bLightingRecipeSuppressed,
		UE::PlayCheck::LightingSettle::IsRecipeSuppressed());
	if (TestEqual(TEXT("the result has one client"), Result.Clients.Num(), 1))
	{
		const FPlayCheckBurstClientResult& Client = Result.Clients[0];
		TestEqual(TEXT("the run's cause is the client's, under its number"), Result.FailureCause,
			FString::Printf(TEXT("player %d: %s"), Client.Player.Number, *Client.FailureCause));
		TestEqual(TEXT("the client's share counts the same lost frames"), Client.MissingFrameReasons.FindRef(TEXT("not_drawn")),
			Result.MissingFrameCount);

		TSharedPtr<FJsonObject> Manifest;
		if (LoadManifest(*this, Result.ManifestPath, Manifest))
		{
			FString ManifestCause;
			TestTrue(TEXT("the manifest carries failure_cause"), Manifest->TryGetStringField(TEXT("failure_cause"), ManifestCause));
			TestEqual(TEXT("the manifest's failure_cause is the client's"), ManifestCause, Client.FailureCause);
			const TSharedPtr<FJsonObject>* Reasons = nullptr;
			if (TestTrue(TEXT("the manifest carries missing_frame_reasons"), Manifest->TryGetObjectField(TEXT("missing_frame_reasons"), Reasons)))
			{
				int32 ManifestNotDrawn = 0;
				TestTrue(TEXT("with its not_drawn count"), (*Reasons)->TryGetNumberField(TEXT("not_drawn"), ManifestNotDrawn));
				TestEqual(TEXT("which is every frame"), ManifestNotDrawn, Result.MissingFrameCount);
			}
			bool bRecipeSuppressed = !Result.bLightingRecipeSuppressed;
			TestTrue(TEXT("the manifest carries lighting_recipe_suppressed"), Manifest->TryGetBoolField(TEXT("lighting_recipe_suppressed"), bRecipeSuppressed));
			TestEqual(TEXT("which is the result's"), bRecipeSuppressed, Result.bLightingRecipeSuppressed);
		}
	}
	return true;
}

// A capture begun with no play session has no player to name: its cause stands alone in the result and in the log.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckNoFramesCauseNoPlaySessionTest,
	"PlayCheck.Capture.NoFramesCause.NoPlaySession", PlayCheckFailureCauseTest::EditorFlags)

bool FPlayCheckNoFramesCauseNoPlaySessionTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckFailureCauseTest;
	if (!CanFilm(*this, nullptr))
	{
		return false;
	}

	AddExpectedMessagePlain(TEXT("was not drawn"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	AddExpectedMessagePlain(TEXT("the run delivered no frames: no play session was live when the capture began"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("no frames delivered; skipping sheet composition"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("delivered no frames and no footage"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("reason=no_frames_delivered"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	const FString Tag = TEXT("playcheck_no_play_session_cause_test");
	FPlayCheckBurstManager Manager;
	FPlayCheckBurstResult Result;
	if (!FilmToResult(*this, Manager, Tag, Result))
	{
		return false;
	}
	ON_SCOPE_EXIT { DeleteCaptures(Tag); };

	TestFalse(TEXT("the run failed"), Result.bSuccess);
	TestEqual(TEXT("the failure reason"), Result.FailureReason, FString(TEXT("no_frames_delivered")));
	TestTrue(FString::Printf(TEXT("the cause opens on the missing play session, under no player (%s)"), *Result.FailureCause),
		Result.FailureCause.StartsWith(TEXT("no play session was live when the capture began")));
	TestFalse(TEXT("and names no player anywhere"), Result.FailureCause.Contains(TEXT("player")));
	if (TestEqual(TEXT("the result has one client"), Result.Clients.Num(), 1))
	{
		TestEqual(TEXT("whose cause is the run's"), Result.Clients[0].FailureCause, Result.FailureCause);
	}
	return true;
}

// An abort ends a Realtime run before a recorder with no footage fails it, so the abort carries the recorder's account:
// in the result under the player, in the client's share and in its manifest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckAbortedRealtimeCauseTest,
	"PlayCheck.Capture.NoFramesCause.AbortedRealtime", PlayCheckFailureCauseTest::EditorFlags)

bool FPlayCheckAbortedRealtimeCauseTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckFailureCauseTest;
	const FScopedTestGameWorld TestWorld;
	if (!CanFilm(*this, TestWorld.Get()))
	{
		return false;
	}

	AddExpectedMessagePlain(TEXT("which has no game viewport"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("realtime capture unavailable"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("stopping the in-flight run"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("failed to start"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("delivered no frames: its recorder could not start"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("reason=module_shutdown"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	const FString Tag = TEXT("playcheck_aborted_realtime_cause_test");
	FPlayCheckBurstManager Manager;
	const uint64 Token = BeginRun(*this, Manager, Tag, /*bRealtime=*/true);
	if (Token == 0)
	{
		return false;
	}
	ON_SCOPE_EXIT { DeleteCaptures(Tag); };
	Manager.Tick(1.0f / 60.0f);
	Manager.Tick(1.0f / 60.0f);
	TestEqual(TEXT("the abort takes the run"), Manager.AbortForShutdown(), Token);
	FPlayCheckBurstResult Result;
	if (!TestTrue(TEXT("the aborted run's result is served"), Manager.TryConsumeResult(Token, Result)))
	{
		return false;
	}

	// An RHI that draws nothing is named after it.
	const FString RecorderCause = TEXT("its recorder could not start: its game viewport has no viewport to record");
	TestFalse(TEXT("the run failed"), Result.bSuccess);
	TestEqual(TEXT("the failure reason is the abort's"), Result.FailureReason, FString(TEXT("module_shutdown")));
	if (TestEqual(TEXT("the result has one client"), Result.Clients.Num(), 1))
	{
		const FPlayCheckBurstClientResult& Client = Result.Clients[0];
		TestTrue(FString::Printf(TEXT("the client's cause opens on its recorder's account (%s)"), *Client.FailureCause),
			Client.FailureCause.StartsWith(RecorderCause));
		TestEqual(TEXT("the run's cause is the client's, under its number"), Result.FailureCause,
			FString::Printf(TEXT("player %d: %s"), Client.Player.Number, *Client.FailureCause));
	}
	TSharedPtr<FJsonObject> Manifest;
	if (LoadManifest(*this, Result.ManifestPath, Manifest))
	{
		FString ManifestCause;
		TestTrue(TEXT("the abort's manifest carries failure_cause"), Manifest->TryGetStringField(TEXT("failure_cause"), ManifestCause));
		TestTrue(TEXT("which opens on the recorder's account"), ManifestCause.StartsWith(RecorderCause));
	}
	return true;
}

// The lost frames are tallied by reason with the earliest one kept, and the cause is built from them, from the state that
// explains an empty run more directly when there is one, and from the RHI when it draws nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckNoFramesCauseLostReasonsTest,
	"PlayCheck.Capture.NoFramesCause.LostReasons", PlayCheckFailureCauseTest::AnyContextFlags)

bool FPlayCheckNoFramesCauseLostReasonsTest::RunTest(const FString& Parameters)
{
	FPlayCheckFilmedClient Filmed;
	Filmed.Player.Number = 1;
	// Only ever compared with null.
	Filmed.Viewport = reinterpret_cast<const FViewport*>(&Filmed);
	TestEqual(TEXT("frames requested with none delivered and none listed missing"),
		FPlayCheckBurstManager::DescribeNoFrameCause(Filmed, /*bRealtime=*/false, 4, 0, FString()),
		FString(TEXT("4 frames were requested and none was delivered or listed missing")));
	TestEqual(TEXT("a run ended before any frame was requested"),
		FPlayCheckBurstManager::DescribeNoFrameCause(Filmed, /*bRealtime=*/false, 0, 0, FString()),
		FString(TEXT("no frame was requested before the run ended")));

	// Noted as each loss is found, which is not frame order.
	FPlayCheckBurstManager::NoteLostFrame(Filmed, TEXT("f_0002.png"), TEXT("not_drawn"), TEXT("before the next frame was due"));
	FPlayCheckBurstManager::NoteLostFrame(Filmed, TEXT("f_0001.png"), TEXT("png_write_failed"), TEXT("D:/Captures/run"));
	TestEqual(TEXT("a frame noted later but numbered lower is the earliest"), Filmed.EarliestLostFrame,
		FString(TEXT("f_0001.png (png_write_failed: D:/Captures/run)")));
	FPlayCheckBurstManager::NoteLostFrame(Filmed, TEXT("f_0004.png"), TEXT("not_drawn"), TEXT("before the run ended"));
	FPlayCheckBurstManager::NoteLostFrame(Filmed, TEXT("f_0000.png"), TEXT("not_drawn"), TEXT("before the next frame was due"));
	FPlayCheckBurstManager::NoteLostFrame(Filmed, TEXT("f_0003.png"), TEXT("png_write_failed"), TEXT("D:/Captures/run"));

	TestEqual(TEXT("every lost frame is listed missing"), Filmed.MissingFrameFilenames.Num(), 5);
	TestEqual(TEXT("not_drawn count"), Filmed.LostFrameReasons.FindRef(TEXT("not_drawn")), 3);
	TestEqual(TEXT("png_write_failed count"), Filmed.LostFrameReasons.FindRef(TEXT("png_write_failed")), 2);
	TestEqual(TEXT("the earliest lost frame keeps its reason and detail"), Filmed.EarliestLostFrame,
		FString(TEXT("f_0000.png (not_drawn: before the next frame was due)")));

	FPlayCheckFilmedClient LongRun;
	FPlayCheckBurstManager::NoteLostFrame(LongRun, TEXT("f_10000.png"), TEXT("readback_slot"), FString());
	FPlayCheckBurstManager::NoteLostFrame(LongRun, TEXT("f_9999.png"), TEXT("readback_failed"), FString());
	FPlayCheckBurstManager::NoteLostFrame(LongRun, TEXT("f_10001.png"), TEXT("readback_slot"), FString());
	TestEqual(TEXT("a frame number with fewer digits is the earlier one, and a reason with no detail stands alone"), LongRun.EarliestLostFrame,
		FString(TEXT("f_9999.png (readback_failed)")));

	const FString LostCause = TEXT("5 of 5 requested frames were lost (not_drawn 3, png_write_failed 2); the earliest was f_0000.png (not_drawn: before the next frame was due)");
	TestEqual(TEXT("the cause counts the lost frames by reason and names the earliest"),
		FPlayCheckBurstManager::DescribeNoFrameCause(Filmed, /*bRealtime=*/false, 5, 0, FString()), LostCause);

	const FString NullRhiHint = FPlayCheckBurstManager::DescribeRhiHint(/*bUsingNullRhi=*/true, TEXT("NVIDIA GeForce RTX 4090"));
	TestEqual(TEXT("NullRHI is named whatever the adapter"), NullRhiHint, FString(TEXT("the RHI is NullRHI, which draws nothing")));
	TestEqual(TEXT("an RHI hint follows the cause"),
		FPlayCheckBurstManager::DescribeNoFrameCause(Filmed, /*bRealtime=*/false, 5, 0, NullRhiHint), LostCause + TEXT("; ") + NullRhiHint);
	const FString SoftwareAdapterHint = FPlayCheckBurstManager::DescribeRhiHint(/*bUsingNullRhi=*/false, TEXT("Microsoft Basic Render Driver"));
	TestTrue(FString::Printf(TEXT("the software adapter is named with what to do about it (%s)"), *SoftwareAdapterHint),
		SoftwareAdapterHint.Contains(TEXT("Microsoft Basic Render Driver")) && SoftwareAdapterHint.Contains(TEXT("restart the machine")));
	TestTrue(TEXT("a hardware adapter gives no hint"),
		FPlayCheckBurstManager::DescribeRhiHint(/*bUsingNullRhi=*/false, TEXT("NVIDIA GeForce RTX 4090")).IsEmpty());

	TestEqual(TEXT("a run ended inside its warm-up says so"),
		FPlayCheckBurstManager::DescribeNoFrameCause(Filmed, /*bRealtime=*/false, 0, 3, FString()),
		FString(TEXT("no frame was requested: the run ended 3 frames before its warm-up did")));
	Filmed.RealtimeNoFootageCause = TEXT("its window never presented while it recorded; the window is minimized");
	TestEqual(TEXT("a Realtime client gives its recorder's account"),
		FPlayCheckBurstManager::DescribeNoFrameCause(Filmed, /*bRealtime=*/true, 0, 0, FString()), Filmed.RealtimeNoFootageCause);
	Filmed.Viewport = nullptr;
	TestTrue(TEXT("a player with no viewport is named before its lost frames"),
		FPlayCheckBurstManager::DescribeNoFrameCause(Filmed, /*bRealtime=*/false, 5, 0, FString()).Contains(TEXT("no game viewport")));
	Filmed.Player.Number = INDEX_NONE;
	const FString NoSessionCause = FPlayCheckBurstManager::DescribeNoFrameCause(Filmed, /*bRealtime=*/false, 5, 0, FString());
	TestEqual(TEXT("a run begun with no play session says so"), NoSessionCause, FString(TEXT("no play session was live when the capture began")));

	TestEqual(TEXT("with no player to name, a cause stands alone"), FPlayCheckBurstManager::MakePlayerFailureCause(INDEX_NONE, NoSessionCause), NoSessionCause);
	TestEqual(TEXT("a player's cause goes under its number"), FPlayCheckBurstManager::MakePlayerFailureCause(2, LostCause), TEXT("player 2: ") + LostCause);
	TestTrue(TEXT("and no cause stays none"), FPlayCheckBurstManager::MakePlayerFailureCause(2, FString()).IsEmpty());
	return true;
}

// The recorder's account of a clip with no footage, branch by branch, and where its window is among the displays.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRealtimeNoFootageCauseTest,
	"PlayCheck.Realtime.NoFootageCause", PlayCheckFailureCauseTest::AnyContextFlags)

bool FPlayCheckRealtimeNoFootageCauseTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckFailureCauseTest;
	using FFacts = FPlayCheckRealtimeRecorder::FNoFootageFacts;

	FFacts NeverPresented;
	NeverPresented.Mp4Status = TEXT("skipped:no_encoder");
	NeverPresented.WindowState = TEXT("the window is minimized");
	TestEqual(TEXT("a window that never presented"), FPlayCheckRealtimeRecorder::DescribeNoFootage(NeverPresented),
		FString(TEXT("its window never presented while it recorded; the window is minimized")));

	FFacts Destroyed = NeverPresented;
	Destroyed.bTargetWindowDestroyed = true;
	Destroyed.WindowState.Reset();
	TestEqual(TEXT("a destroyed window"), FPlayCheckRealtimeRecorder::DescribeNoFootage(Destroyed),
		FString(TEXT("its window never presented while it recorded (the window was destroyed)")));

	FFacts NeverRendered;
	NeverRendered.bFilmRenderTarget = true;
	NeverRendered.Mp4Status = TEXT("skipped:no_encoder");
	TestEqual(TEXT("a viewport that never rendered"), FPlayCheckRealtimeRecorder::DescribeNoFootage(NeverRendered),
		FString(TEXT("its viewport never rendered while it recorded")));

	FFacts Unpainted;
	Unpainted.Mp4Status = TEXT("skipped:no_encoder");
	Unpainted.TargetDrawCount = 40;
	Unpainted.RectUnresolvedSkipCount = 40;
	TestEqual(TEXT("presents without a painted viewport"), FPlayCheckRealtimeRecorder::DescribeNoFootage(Unpainted),
		FString(TEXT("its window presented 40 times, none with its viewport painted into it")));

	FFacts AllEarly;
	AllEarly.Mp4Status = TEXT("skipped:no_frames");
	AllEarly.TargetDrawCount = 30;
	AllEarly.BeforeFirstFrameSkippedCount = 22;
	AllEarly.WarmupSkipCount = 8;
	TestEqual(TEXT("draws that all came before the clip's first frame"), FPlayCheckRealtimeRecorder::DescribeNoFootage(AllEarly),
		FString(TEXT("its window drew 30 times and the clip kept none: 22 held back for a lighting settle or the input display, 8 in the warm-up")));

	FFacts PartlyUnpainted;
	PartlyUnpainted.Mp4Status = TEXT("skipped:no_frames");
	PartlyUnpainted.TargetDrawCount = 30;
	PartlyUnpainted.RectUnresolvedSkipCount = 10;
	PartlyUnpainted.BeforeFirstFrameSkippedCount = 20;
	TestEqual(TEXT("every discarded draw is counted, so the parts add up to the total"), FPlayCheckRealtimeRecorder::DescribeNoFootage(PartlyUnpainted),
		FString(TEXT("its window drew 30 times and the clip kept none: 10 without its viewport painted into the window, 20 held back for a lighting settle or the input display")));

	FFacts Refused;
	Refused.Mp4Status = TEXT("failed");
	Refused.Mp4Error = TEXT("no session left");
	Refused.TargetDrawCount = 12;
	Refused.FedFrameCount = 12;
	Refused.LostStillCount = 2;
	Refused.bEncoderOpenFailed = true;
	TestEqual(TEXT("an encoder that refused to open"), FPlayCheckRealtimeRecorder::DescribeNoFootage(Refused),
		FString(TEXT("its window drew 12 times but the encoder refused to open: no session left")));

	FFacts RefusedInHold = AllEarly;
	RefusedInHold.Mp4Status = TEXT("failed");
	RefusedInHold.Mp4Error = TEXT("no session left");
	RefusedInHold.bEncoderOpenFailed = true;
	TestEqual(TEXT("a refusal is named when the run also ended before the clip's first frame"), FPlayCheckRealtimeRecorder::DescribeNoFootage(RefusedInHold),
		FString(TEXT("its window drew 30 times (22 held back for a lighting settle or the input display, 8 in the warm-up) but the encoder refused to open: no session left")));

	FFacts Counted = Refused;
	Counted.bEncoderOpenFailed = false;
	Counted.EncodedFrameCount = 10;
	TestEqual(TEXT("otherwise the counts"), FPlayCheckRealtimeRecorder::DescribeNoFootage(Counted),
		FString(TEXT("its window drew 12 times: 12 frames fed, 10 sent to the encoder, 2 stills lost, mp4 failed: no session left")));
	Counted.TargetDrawCount = 15;
	Counted.WarmupSkipCount = 3;
	TestEqual(TEXT("with the draws discarded before them"), FPlayCheckRealtimeRecorder::DescribeNoFootage(Counted),
		FString(TEXT("its window drew 15 times: 3 in the warm-up, 12 frames fed, 10 sent to the encoder, 2 stills lost, mp4 failed: no session left")));

	FFacts WithStill = NeverPresented;
	WithStill.DeliveredStillCount = 1;
	TestTrue(TEXT("a recording that left a still has no cause"), FPlayCheckRealtimeRecorder::DescribeNoFootage(WithStill).IsEmpty());
	FFacts WithMp4 = NeverPresented;
	WithMp4.Mp4Status = TEXT("ok");
	TestTrue(TEXT("nor has one that left an mp4"), FPlayCheckRealtimeRecorder::DescribeNoFootage(WithMp4).IsEmpty());

	const FDisplayMetrics TwoDisplays = MakeTwoDisplays();
	TestEqual(TEXT("a window on the second display"),
		FPlayCheckRealtimeRecorder::DescribeWindowPlacement(FSlateRect(2600.0f, 40.0f, 4200.0f, 940.0f), TwoDisplays),
		FString(TEXT("the window, at 2600,40, 1600x900, is mostly on display 2 of 2 (RIGHT), not the primary one")));
	TestEqual(TEXT("a window on the primary display"),
		FPlayCheckRealtimeRecorder::DescribeWindowPlacement(FSlateRect(100.0f, 100.0f, 1060.0f, 640.0f), TwoDisplays),
		FString(TEXT("the window, at 100,100, 960x540, is mostly on display 1 of 2 (LEFT), the primary one")));
	TestEqual(TEXT("a window straddling both goes to the one holding most of it"),
		FPlayCheckRealtimeRecorder::DescribeWindowPlacement(FSlateRect(1820.0f, 0.0f, 2820.0f, 500.0f), TwoDisplays),
		FString(TEXT("the window, at 1820,0, 1000x500, is mostly on display 2 of 2 (RIGHT), not the primary one")));
	TestEqual(TEXT("a window off every display"),
		FPlayCheckRealtimeRecorder::DescribeWindowPlacement(FSlateRect(-6000.0f, 0.0f, -4400.0f, 900.0f), TwoDisplays),
		FString(TEXT("the window, at -6000,0, 1600x900, is on no display")));

	FDisplayMetrics NoMonitors;
	NoMonitors.VirtualDisplayRect = FPlatformRect(0, 0, 1920, 1080);
	TestEqual(TEXT("a desktop that lists no display"),
		FPlayCheckRealtimeRecorder::DescribeWindowPlacement(FSlateRect(100.0f, 100.0f, 1060.0f, 640.0f), NoMonitors),
		FString(TEXT("the window, at 100,100, 960x540, is on the desktop, which lists no display")));
	TestEqual(TEXT("and a window off it"),
		FPlayCheckRealtimeRecorder::DescribeWindowPlacement(FSlateRect(-6000.0f, 0.0f, -4400.0f, 900.0f), NoMonitors),
		FString(TEXT("the window, at -6000,0, 1600x900, is on no display")));
	return true;
}

// combined.mp4 is still written when a filmed player has no mp4, names that player, and reads as "partial" rather than
// "ok"; with every player's footage it stays "ok".
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckCombinedPartialTest,
	"PlayCheck.Capture.CombinedPartial", PlayCheckFailureCauseTest::AnyContextFlags)

bool FPlayCheckCombinedPartialTest::RunTest(const FString& Parameters)
{
	FPlayCheckCrossClientRecord Failed;
	Failed.CombinedMp4Status = TEXT("failed");
	Failed.CombinedMissingPlayers = { 2 };
	TestEqual(TEXT("only a written combined.mp4 is called partial: a failed one stays failed with a player missing"),
		FPlayCheckBurstManager::GetCombinedMp4Status(Failed), FString(TEXT("failed")));

	// The clip is encoded and decoded through Media Foundation, which Windows N and Server installs can lack.
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(TEXT("skipped: Media Foundation is not installed on this machine"));
		return true;
	}
	const FString RunDirectory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("PlayCheckCombinedPartial"));
	IFileManager::Get().DeleteDirectory(*RunDirectory, /*RequireExists=*/false, /*Tree=*/true);
	IFileManager::Get().MakeDirectory(*RunDirectory, /*Tree=*/true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*RunDirectory, /*RequireExists=*/false, /*Tree=*/true);
	};

	constexpr int32 Fps = 30;
	constexpr int32 ClipFrames = 6;
	const FString ClientMp4Path = RunDirectory / TEXT("client_1.mp4");
	const FPlayCheckMp4EncodeOutcome Clip = UE::PlayCheck::EncodeFrameSequenceOnWorker(ClientMp4Path, ClipFrames, Fps, Fps,
		[](const int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError) -> bool
		{
			OutWidth = 320;
			OutHeight = 180;
			OutPixels.Init(FColor(static_cast<uint8>(40 * FrameIndex), 128, 64, 255), OutWidth * OutHeight);
			return true;
		});
	if (!TestTrue(FString::Printf(TEXT("the client's clip is encoded (%s)"), *Clip.Error), Clip.bSuccess))
	{
		return false;
	}

	const FPlayCheckCrossClientRecord Partial = FPlayCheckBurstManager::EncodeCombinedFromMp4sForTest(RunDirectory,
		{ TPair<int32, FString>(1, ClientMp4Path), TPair<int32, FString>(2, FString()) }, Fps);
	TestEqual(FString::Printf(TEXT("combined.mp4 is written without player 2 (%s)"), *Partial.CombinedMp4Error),
		Partial.CombinedMp4Status, FString(TEXT("ok")));
	TestTrue(TEXT("player 2 is named missing"), Partial.CombinedMissingPlayers == TArray<int32>({ 2 }));
	TestEqual(TEXT("which the published status calls partial"), FPlayCheckBurstManager::GetCombinedMp4Status(Partial), FString(TEXT("partial")));
	TestTrue(TEXT("the file is there"), IFileManager::Get().FileSize(*(RunDirectory / Partial.CombinedMp4Filename)) > 0);
	TestTrue(TEXT("and is a finished container"),
		ReadPlayCheckMp4Contents(RunDirectory / Partial.CombinedMp4Filename) == EPlayCheckMp4Contents::Complete);
	TestTrue(TEXT("with frames in it"), Partial.CombinedFrameCount > 0);

	const FPlayCheckCrossClientRecord Whole = FPlayCheckBurstManager::EncodeCombinedFromMp4sForTest(RunDirectory,
		{ TPair<int32, FString>(1, ClientMp4Path), TPair<int32, FString>(2, ClientMp4Path) }, Fps);
	TestEqual(FString::Printf(TEXT("combined.mp4 is written with both players (%s)"), *Whole.CombinedMp4Error),
		Whole.CombinedMp4Status, FString(TEXT("ok")));
	TestTrue(TEXT("no player is missing"), Whole.CombinedMissingPlayers.IsEmpty());
	TestEqual(TEXT("and the status stays ok"), FPlayCheckBurstManager::GetCombinedMp4Status(Whole), FString(TEXT("ok")));

	const FPlayCheckCrossClientRecord None = FPlayCheckBurstManager::EncodeCombinedFromMp4sForTest(RunDirectory,
		{ TPair<int32, FString>(1, FString()), TPair<int32, FString>(2, FString()) }, Fps);
	TestEqual(TEXT("with no player's mp4 nothing is written, and that status is not rewritten"),
		FPlayCheckBurstManager::GetCombinedMp4Status(None), FString(TEXT("skipped:no_client_mp4")));
	return true;
}

// What a failed run's waiter is told opens the same with or without a cause, which follows it: callers match the text by
// its start.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckFailureTextTest,
	"PlayCheck.Capture.FailureTextKeepsItsStart", PlayCheckFailureCauseTest::AnyContextFlags)

bool FPlayCheckFailureTextTest::RunTest(const FString& Parameters)
{
	FPlayCheckBurstResult BurstResult;
	BurstResult.RunToken = 42;
	BurstResult.Tag = TEXT("door");
	BurstResult.FailureReason = TEXT("realtime_encoder_failed: players 2; no_frames_delivered: player 2");
	BurstResult.Mp4Status = TEXT("partial");

	FPlayCheckCaptureResult Result = FPlayCheckCaptureResult::FromBurstResult(BurstResult);
	const FString WithoutCause = Result.DescribeFailure();
	TestEqual(TEXT("without a cause the text ends at the manifest path"), WithoutCause,
		FString(TEXT("capture 'door' (token 42) failed: realtime_encoder_failed: players 2; no_frames_delivered: player 2; mp4_status=partial; 0 frames; manifest ")));

	BurstResult.FailureCause = TEXT("player 2: its window never presented while it recorded; the window is minimized");
	Result = FPlayCheckCaptureResult::FromBurstResult(BurstResult);
	TestEqual(TEXT("the cause follows it"), Result.DescribeFailure(), WithoutCause + TEXT("; cause: ") + BurstResult.FailureCause);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
