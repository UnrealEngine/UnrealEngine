// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "Math/Range.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlayerTestEventRecorder.h"
#include "MediaPlayerTestFakes.h"
#include "MediaSampleQueue.h"
#include "Misc/ScopeExit.h"
#include "Misc/Timespan.h"
#include "StreamMediaSource.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"


namespace UE::MediaFrameworkTests::PlayerTiming
{
	/** Times in seconds at full tick precision, for messages. */
	FString FormatTimes(TConstArrayView<FTimespan> InTimes)
	{
		FString Result;
		for (const FTimespan& Time : InTimes)
		{
			if (!Result.IsEmpty())
			{
				Result += TEXT(", ");
			}
			Result += FString::Printf(TEXT("%.7f"), Time.GetTotalSeconds());
		}
		return Result;
	}

	/** Exact comparison: every time in these tests is a whole number of ticks, so any difference is a timing change. */
	bool TestTimeEqual(FAutomationTestBase& InTest, const FString& InWhat, const FTimespan& InActual, const FTimespan& InExpected)
	{
		if (InActual != InExpected)
		{
			InTest.AddError(FString::Printf(TEXT("%s: expected %.7f s, but it was %.7f s."), *InWhat, InExpected.GetTotalSeconds(), InActual.GetTotalSeconds()));
			return false;
		}
		return true;
	}
}


BEGIN_DEFINE_SPEC(FMediaPlayerTimingSpec, "Media.Player.Contract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FMediaPlayerTimingSpec)


void FMediaPlayerTimingSpec::Define()
{
	using namespace UE::MediaTestSupport;
	using namespace UE::MediaFrameworkTests::PlayerTiming;

	Describe(TEXT("Rate"), [this]()
	{
		It(TEXT("PlayBeforeOpenCompletesIsRejectedNotDeferred"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FString Url(TEXT("timing-playbeforeopen://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingPlayBeforeOpenPlayer"), TEXT("timing-playbeforeopen://"));
			Factory.PlayerConfig.OpenMode = EFakeOpenMode::Deferred;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			const UMediaPlayerTestEventRecorder& Recorder = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			AddExpectedMessagePlain(TEXT("Playback rate change failed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			TestFalse(TEXT("Play before the open completes is rejected"), MediaPlayer->Play());
			TestEqual(TEXT("The rate stays zero while the open is pending"), MediaPlayer->GetRate(), 0.0f);

			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The fake player was created"), FakePlayer.IsValid()))
			{
				return;
			}
			FakePlayer->CompleteOpen();
			Rig.Tick(2);

			TestEqual(TEXT("The open completes"), Recorder.Count(TEXT("Opened:") + Url), 1);
			TestFalse(TEXT("The rejected Play is not applied once the open completes"), MediaPlayer->IsPlaying());
			TestEqual(TEXT("No playback start is reported"), Recorder.Count(TEXT("Resumed")), 0);

			TestTrue(TEXT("Play after the open completed is accepted"), MediaPlayer->Play());
			Rig.Tick();
			TestTrue(TEXT("Playback runs"), MediaPlayer->IsPlaying());
			TestEqual(TEXT("The playback start is reported once"), Recorder.Count(TEXT("Resumed")), 1);
		});

		It(TEXT("UnsupportedRatePausesAndReportsFailure"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingUnsupportedRatePlayer"), TEXT("timing-unsupportedrate://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ true);
			UMediaPlayerTestEventRecorder& Recorder = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-unsupportedrate://clip"))));
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("Playback runs before the rate change"), FakePlayer.IsValid() && MediaPlayer->IsPlaying()))
			{
				return;
			}

			Recorder.Reset();
			TestFalse(TEXT("A rate the player does not support is refused"), MediaPlayer->SetRate(4.0f));
			TestTrue(TEXT("The player is asked to pause instead"), (FakePlayer->RateRequests.Num() > 0) && (FakePlayer->RateRequests.Last() == 0.0f));
			TestEqual(TEXT("The rate is zero"), MediaPlayer->GetRate(), 0.0f);
			TestTrue(TEXT("The player is paused"), MediaPlayer->IsPaused());

			Rig.Tick();
			TestEqual(FString::Printf(TEXT("The pause is reported once (events: %s)"), *Recorder.Join()), Recorder.Count(TEXT("Suspended")), 1);
		});
	});

	Describe(TEXT("Seek"), [this]()
	{
		It(TEXT("DisplayTimeIsTargetWhileSeekIsInFlight"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingDisplayTimePlayer"), TEXT("timing-displaytime://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			const TSharedRef<FMediaTextureSampleQueue, ESPMode::ThreadSafe> VideoSink = Rig.AddVideoSink(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-displaytime://clip"))));
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The fake player was created"), FakePlayer.IsValid()))
			{
				return;
			}

			const FTimespan FrameDuration = FTimespan::FromMilliseconds(100);
			FakePlayer->AddVideoFrame(FTimespan::Zero(), FrameDuration);
			Rig.Tick();
			TestEqual(TEXT("The first frame reaches the video sink"), VideoSink->Num(), 1);

			const TSharedRef<FMediaPlayerFacade, ESPMode::ThreadSafe> Facade = MediaPlayer->GetPlayerFacade();
			const FTimespan SeekTime = FTimespan::FromSeconds(5.0);
			TestTrue(TEXT("The seek starts"), MediaPlayer->Seek(SeekTime));
			Rig.Tick(2);
			TestTrue(TEXT("The seek is in flight until a frame of the new position arrives"), Facade->IsSeeking());
			TestTimeEqual(*this, TEXT("While seeking, the display time is the seek target"), MediaPlayer->GetDisplayTime(), SeekTime);
			TestTimeEqual(*this, TEXT("While seeking, the playback time is the frame still shown"), MediaPlayer->GetTime(), FTimespan::Zero());

			FakePlayer->AddVideoFrame(SeekTime, FrameDuration);
			Rig.Tick();
			TestFalse(TEXT("The first frame of the new position lands the seek"), Facade->IsSeeking());
			TestTimeEqual(*this, TEXT("Once the seek landed, the playback time is the new frame"), MediaPlayer->GetTime(), SeekTime);
			TestTimeEqual(*this, TEXT("Once the seek landed, the display time is the new frame"), MediaPlayer->GetDisplayTime(), SeekTime);
		});

		It(TEXT("ScrubAfterCompletedSeekReachesV1Player"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingScrubV1Player"), TEXT("timing-scrubv1://"));
			Factory.PlayerConfig.bUsePlaybackTimingV2 = false;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			const UMediaPlayerTestEventRecorder& Recorder = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-scrubv1://clip"))));
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The fake player was created"), FakePlayer.IsValid()))
			{
				return;
			}

			TestTrue(TEXT("The seek starts"), MediaPlayer->Seek(FTimespan::FromSeconds(2.0)));
			Rig.Tick(2);
			const TArray<FTimespan> SeeksBeforeScrub = { FTimespan::FromSeconds(2.0) };
			TestEqual(TEXT("The player reports the seek completed"), Recorder.Count(TEXT("SeekCompleted")), 1);
			TestTrue(FString::Printf(TEXT("The player got the seek (seeks: %s)"), *FormatTimes(FakePlayer->SeekRequests)), FakePlayer->SeekRequests == SeeksBeforeScrub);

			const FTimespan ScrubTime = FTimespan::FromSeconds(4.0);
			TestTrue(TEXT("The scrub is accepted"), MediaPlayer->Scrub(ScrubTime));
			Rig.Tick(2);
			TestTrue(FString::Printf(TEXT("A scrub after the seek completed reaches the player (seeks: %s)"), *FormatTimes(FakePlayer->SeekRequests)),
				(FakePlayer->SeekRequests.Num() > 0) && (FakePlayer->SeekRequests.Last() == ScrubTime));
		});

		It(TEXT("ScrubAfterSeekToEndReachesV2Player"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingScrubEndPlayer"), TEXT("timing-scrubend://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ true);
			Rig.AddVideoSink(MediaPlayer);
			const UMediaPlayerTestEventRecorder& Recorder = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-scrubend://clip"))));
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The fake player was created"), FakePlayer.IsValid()))
			{
				return;
			}
			FakePlayer->AddVideoFrame(FTimespan::Zero(), FTimespan::FromMilliseconds(100));
			Rig.Tick();

			// No frame follows the end, so only the end event can tell that this seek is over.
			const FTimespan EndTime = MediaPlayer->GetDuration();
			TestTrue(TEXT("The seek to the end starts"), MediaPlayer->Seek(EndTime));
			FakePlayer->ReachEnd();
			Rig.Tick(2);
			const TArray<FTimespan> SeeksBeforeScrub = { EndTime };
			TestTrue(FString::Printf(TEXT("The player got the seek to the end (seeks: %s)"), *FormatTimes(FakePlayer->SeekRequests)), FakePlayer->SeekRequests == SeeksBeforeScrub);
			TestEqual(TEXT("The end is reported"), Recorder.Count(TEXT("EndReached")), 1);

			const FTimespan ScrubTime = FTimespan::FromSeconds(1.0);
			TestTrue(TEXT("The scrub is accepted"), MediaPlayer->Scrub(ScrubTime));
			Rig.Tick(3);
			TestTrue(FString::Printf(TEXT("A scrub after a seek to the end reaches the player (seeks: %s)"), *FormatTimes(FakePlayer->SeekRequests)),
				(FakePlayer->SeekRequests.Num() > 0) && (FakePlayer->SeekRequests.Last() == ScrubTime));
		});

		It(TEXT("ScrubDuringSeekRunsOnceTheSeekLands"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingScrubDuringSeekPlayer"), TEXT("timing-scrubduringseek://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			Rig.AddVideoSink(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-scrubduringseek://clip"))));
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The fake player was created"), FakePlayer.IsValid()))
			{
				return;
			}
			const FTimespan FrameDuration = FTimespan::FromMilliseconds(100);
			FakePlayer->AddVideoFrame(FTimespan::Zero(), FrameDuration);
			Rig.Tick();

			const FTimespan SeekTime = FTimespan::FromSeconds(2.0);
			const FTimespan LastScrubTime = FTimespan::FromSeconds(6.0);
			TestTrue(TEXT("The seek starts"), MediaPlayer->Seek(SeekTime));
			TestTrue(TEXT("A scrub during the seek is accepted"), MediaPlayer->Scrub(FTimespan::FromSeconds(4.0)));
			TestTrue(TEXT("A second scrub during the seek is accepted"), MediaPlayer->Scrub(LastScrubTime));
			Rig.Tick(2);
			const TArray<FTimespan> SeeksBeforeLanding = { SeekTime };
			TestTrue(FString::Printf(TEXT("Scrubs wait for the seek in flight (seeks: %s)"), *FormatTimes(FakePlayer->SeekRequests)), FakePlayer->SeekRequests == SeeksBeforeLanding);

			FakePlayer->AddVideoFrame(SeekTime, FrameDuration);
			Rig.Tick(2);
			const TArray<FTimespan> SeeksAfterLanding = { SeekTime, LastScrubTime };
			TestTrue(FString::Printf(TEXT("Once the seek lands, only the latest scrub runs (seeks: %s)"), *FormatTimes(FakePlayer->SeekRequests)), FakePlayer->SeekRequests == SeeksAfterLanding);
		});

		It(TEXT("TargetIsClampedToMediaOrWrappedWhenLooping"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingSeekClampPlayer"), TEXT("timing-seekclamp://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-seekclamp://clip"))));
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The fake player was created"), FakePlayer.IsValid()))
			{
				return;
			}

			TestTrue(TEXT("Seek past the end"), MediaPlayer->Seek(FTimespan::FromSeconds(15.0)));
			TestTrue(TEXT("Seek before the start"), MediaPlayer->Seek(FTimespan::FromSeconds(-3.0)));
			TestTrue(TEXT("Looping reaches the player of a single entry"), MediaPlayer->SetLooping(true));
			TestTrue(TEXT("Looping seek past the end"), MediaPlayer->Seek(FTimespan::FromSeconds(13.0)));
			TestTrue(TEXT("Looping seek before the start"), MediaPlayer->Seek(FTimespan::FromSeconds(-2.0)));

			const TArray<FTimespan> ExpectedSeeks = { FTimespan::FromSeconds(10.0), FTimespan::Zero(), FTimespan::FromSeconds(3.0), FTimespan::FromSeconds(8.0) };
			TestTrue(FString::Printf(TEXT("Seek targets are clamped to the media, or wrapped around it when looping (expected: %s; seeks: %s)"),
				*FormatTimes(ExpectedSeeks), *FormatTimes(FakePlayer->SeekRequests)), FakePlayer->SeekRequests == ExpectedSeeks);
		});
	});

	Describe(TEXT("Time"), [this]()
	{
		It(TEXT("V1TimeIsPlayerTimeMinusDelayNeverNegative"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingV1DelayPlayer"), TEXT("timing-v1delay://"));
			Factory.PlayerConfig.bUsePlaybackTimingV2 = false;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-v1delay://clip"))));
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The fake player was created"), FakePlayer.IsValid()))
			{
				return;
			}

			FakePlayer->SetPlayerTime(FTimespan::FromSeconds(5.0));
			MediaPlayer->SetTimeDelay(FTimespan::FromSeconds(2.0));
			TestTimeEqual(*this, TEXT("The time is the player's time minus the delay"), MediaPlayer->GetTime(), FTimespan::FromSeconds(3.0));

			FakePlayer->SetPlayerTime(FTimespan::FromSeconds(1.0));
			TestTimeEqual(*this, TEXT("A delay longer than the player's time gives zero, not a negative time"), MediaPlayer->GetTime(), FTimespan::Zero());
		});

		It(TEXT("VideoOnlyClockAdvancesByDeltaTimesRate"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingVideoClockPlayer"), TEXT("timing-videoclock://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ true);
			Rig.AddVideoSink(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-videoclock://clip"))));
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The fake player was created"), FakePlayer.IsValid()))
			{
				return;
			}

			// Without audio, the frame-time delta drives playback: each frame advances the time by its delta times the rate.
			const FTimespan FrameDuration = FTimespan::FromMilliseconds(100);
			for (int32 Frame = 0; Frame < 30; ++Frame)
			{
				FakePlayer->AddVideoFrame(FrameDuration * Frame, FrameDuration);
			}

			// The first engine frame is one video frame long and shows the first video frame.
			Rig.Tick(1, FrameDuration);
			TestTimeEqual(*this, TEXT("The first engine frame shows the first video frame"), MediaPlayer->GetTime(), FTimespan::Zero());

			// Each later engine frame spans two video frames, so a time that steps one video frame per engine frame does not match the delta.
			const FTimespan Step = FrameDuration * 2;
			FTimespan Previous = MediaPlayer->GetTime();
			for (int32 Frame = 1; Frame <= 3; ++Frame)
			{
				Rig.Tick(1, Step);
				const FTimespan Now = MediaPlayer->GetTime();
				TestTimeEqual(*this, FString::Printf(TEXT("At rate 1, engine frame %d advances the time by its delta"), Frame), Now - Previous, Step);
				Previous = Now;
			}

			// This loop ticks with the same delta as the rate 1 loop. Only the rate changes the advance.
			TestTrue(TEXT("Rate 2 is accepted"), MediaPlayer->SetRate(2.0f));
			for (int32 Frame = 4; Frame <= 6; ++Frame)
			{
				Rig.Tick(1, Step);
				const FTimespan Now = MediaPlayer->GetTime();
				TestTimeEqual(*this, FString::Printf(TEXT("At rate 2, engine frame %d advances the time by twice its delta"), Frame), Now - Previous, Step * 2);
				Previous = Now;
			}
		});
	});

	Describe(TEXT("Block"), [this]()
	{
		It(TEXT("BlockOnMissingFrameTimesOutAndDisablesBlocking"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			IConsoleVariable* TimeoutVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("MediaUtils.BlockOnFetchTimeout"));
			if (!TestNotNull(TEXT("The block on fetch timeout can be set"), TimeoutVariable))
			{
				return;
			}

			// A value set with a higher priority, for example from the console, keeps the short timeout from taking effect.
			if ((TimeoutVariable->GetFlags() & ECVF_SetByMask) > ECVF_SetByCode)
			{
				AddError(TEXT("A value set with a higher priority than code, for example from the console, keeps the test from setting the short timeout"));
				return;
			}

			// The default timeout is seconds long; the behavior on timeout is the same with a short one. Set replaces a value
			// that code set before, so the test puts that value back after it. GetString uses %g, which keeps only 6 significant
			// digits. The test saves the value with GetFloat and sets it back with %.9g. 9 significant digits give the same float.
			const bool bHadValueFromCode = (TimeoutVariable->GetFlags() & ECVF_SetByMask) == ECVF_SetByCode;
			const float ValueFromCode = TimeoutVariable->GetFloat();
			TimeoutVariable->Set(0.2f, ECVF_SetByCode);
			ON_SCOPE_EXIT
			{
				if (bHadValueFromCode)
				{
					TimeoutVariable->Set(*FString::Printf(TEXT("%.9g"), ValueFromCode), ECVF_SetByCode);
				}
				else
				{
					TimeoutVariable->Unset(ECVF_SetByCode);
				}
			};
			if (!TestEqual(TEXT("The short timeout is in effect"), TimeoutVariable->GetFloat(), 0.2f))
			{
				return;
			}
			AddExpectedError(TEXT("Blocking media playback timed out"), EAutomationExpectedErrorFlags::Contains, 1);

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("TimingBlockPlayer"), TEXT("timing-block://"));
			Factory.PlayerConfig.bCanBlockOnFetch = true;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ true);
			Rig.AddVideoSink(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("timing-block://clip"))));
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("Playback runs"), FakePlayer.IsValid() && MediaPlayer->IsPlaying()))
			{
				return;
			}

			const FTimespan BlockStart = FTimespan::FromSeconds(1.0);
			MediaPlayer->SetBlockOnTimeRange(TRange<FTimespan>(BlockStart, BlockStart + FTimespan::FromSeconds(1.0 / 30.0)));
			Rig.Tick();
			const int32 NumBlockingTicks = FakePlayer->NumBlockingTickInputs;
			TestTrue(TEXT("The facade blocks on the missing frame until the timeout"), NumBlockingTicks > 0);

			Rig.Tick(2);
			TestEqual(TEXT("After the timeout, blocking is off for the rest of the playback session"), FakePlayer->NumBlockingTickInputs, NumBlockingTicks);

			// The facade also does not block on a new range. This shows that the timeout turned off blocking for the playback
			// session, not only for the range that timed out. The facade blocks only while playback runs, so check that first.
			if (!TestTrue(TEXT("Playback still runs after the timeout"), MediaPlayer->IsPlaying()))
			{
				return;
			}
			const FTimespan NextBlockStart = FTimespan::FromSeconds(2.0);
			MediaPlayer->SetBlockOnTimeRange(TRange<FTimespan>(NextBlockStart, NextBlockStart + FTimespan::FromSeconds(1.0 / 30.0)));
			Rig.Tick(2);
			TestEqual(TEXT("The facade does not block on a range set after the timeout"), FakePlayer->NumBlockingTickInputs, NumBlockingTicks);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
