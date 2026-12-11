// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "IMediaControls.h"
#include "MediaPlayer.h"
#include "MediaPlayerTestEventRecorder.h"
#include "MediaPlayerTestFakes.h"
#include "StreamMediaSource.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

/**
 * The events a media player reports to its users (OnMediaOpened, OnMediaOpenFailed, OnMediaClosed, OnEndReached,
 * OnPlaybackResumed, OnPlaybackSuspended, OnTracksChanged), their order and their counts, for opens, closes and reopens in
 * every order.
 */
BEGIN_DEFINE_SPEC(FMediaPlayerEventsSpec, "Media.Player.Contract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FMediaPlayerEventsSpec)

void FMediaPlayerEventsSpec::Define()
{
	using namespace UE::MediaTestSupport;

	Describe(TEXT("Events"), [this]()
	{
		It(TEXT("CloseDuringOpenReportsOnlyClosed"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevclosedopen://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevclosedopen://"));
			Factory.PlayerConfig.OpenMode = EFakeOpenMode::Deferred;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			Rig.Tick();
			MediaPlayer->Close();
			Rig.Tick(3);

			TestEqual(TEXT("Closing while the media opens reports the close and nothing else"), Events.Join(), FString(TEXT("Closed")));
			TestTrue(TEXT("The player has no media"), MediaPlayer->GetUrl().IsEmpty());
		});

		It(TEXT("CloseInSameFrameDropsQueuedOpened"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevclosesameframe://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevclosesameframe://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			// The player reports the open from inside Open; the events wait for the next frame, and the close comes first.
			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestValid(TEXT("The fake player opens the media"), FakePlayer))
			{
				return;
			}
			MediaPlayer->Close();
			Rig.Tick(3);

			TestEqual(TEXT("Media closed before its open was reported is not reported as opened"), Events.Count(TEXT("Opened:")), 0);
			TestEqual(TEXT("Only the close is reported"), Events.Join(), FString(TEXT("Closed")));
			TestFalse(TEXT("Play on open does not start the closed media"), MediaPlayer->IsPlaying());
			TestEqual(TEXT("The closed media is not asked to play"), FakePlayer->RateRequests.Num(), 0);
		});

		It(TEXT("EndReachedReportedOnceAndPlaybackStops"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevend://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevend://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			Rig.Tick(2);
			TestTrue(TEXT("Play on open starts playback"), MediaPlayer->IsPlaying());
			TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestValid(TEXT("The fake player plays the media"), FakePlayer))
			{
				return;
			}

			Events.Reset();
			FakePlayer->ReachEnd();
			Rig.Tick(3);

			TestEqual(TEXT("The end is reported once"), Events.Join(), FString(TEXT("EndReached")));
			TestFalse(TEXT("Playback stops at the end"), MediaPlayer->IsPlaying());
			TestEqualSensitive(TEXT("The media stays open at its end"), MediaPlayer->GetUrl(), Url);
			TestEqual(TEXT("A single source is not opened again"), FakePlayer->NumOpenCalls, 1);
			TestEqual(TEXT("... and no new player is created for it"), Factory.NumCreatePlayerCalls, 1);
		});

		It(TEXT("LoopSetBeforeOpenReachesTheNativePlayer"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevloop://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevloop://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();

			// No native player exists yet, so the setting can only be applied once the media opens.
			MediaPlayer->SetLooping(true);
			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			Rig.Tick(2);
			TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestValid(TEXT("The fake player plays the media"), FakePlayer))
			{
				return;
			}
			TestTrue(TEXT("Looping set before the open reaches the native player"), FakePlayer->GetControls().IsLooping());
			TestTrue(TEXT("The media player reports looping"), MediaPlayer->IsLooping());
		});

		It(TEXT("OpenFailedDelegateReportsTheFailedUrl"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevfailedurl://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevfailedurl://"));
			Factory.PlayerConfig.OpenMode = EFakeOpenMode::Deferred;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			Rig.Tick();
			if (TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin())
			{
				FakePlayer->FailOpen();
			}
			Rig.Tick(2);

			TestEqualSensitive(TEXT("OnMediaOpenFailed reports the URL that failed"), Events.Join(), TEXT("OpenFailed:") + Url);
		});

		It(TEXT("OpenFailedReportedOnceAndUrlCleared"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevfailedonce://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevfailedonce://"));
			Factory.PlayerConfig.OpenMode = EFakeOpenMode::Deferred;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			TestEqualSensitive(TEXT("The URL is known while the media opens"), MediaPlayer->GetUrl(), Url);
			TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestValid(TEXT("The fake player opens the media"), FakePlayer))
			{
				return;
			}
			FakePlayer->FailOpen();
			Rig.Tick(3);

			TestEqual(TEXT("The failure is reported once"), Events.Count(TEXT("OpenFailed:")), 1);
			TestEqual(TEXT("Failed media is not reported as opened"), Events.Count(TEXT("Opened:")), 0);
			TestTrue(TEXT("The player has no media after the failure"), MediaPlayer->GetUrl().IsEmpty());
			TestTrue(TEXT("The player reports the error"), MediaPlayer->HasError());
			TestEqual(TEXT("A single source that failed is not retried"), FakePlayer->NumOpenCalls, 1);
			TestEqual(TEXT("... and no new player is created for it"), Factory.NumCreatePlayerCalls, 1);
		});

		It(TEXT("OpenReportsTracksThenOpenedOnTheNextTick"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevopenorder://clip"));
			Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevopenorder://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			TestEqual(TEXT("Nothing is reported from inside OpenSource, even for a player that opens synchronously"), Events.Events.Num(), 0);

			Rig.Tick();
			TestEqualSensitive(TEXT("The next frame reports the tracks, then the open, with its URL"), Events.Join(), TEXT("TracksChanged,Opened:") + Url);
			TestTrue(TEXT("The media is ready"), MediaPlayer->IsReady());
		});

		It(TEXT("OpenWhileOpenReportsClosedThenOpened"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString FirstUrl(TEXT("mpcevreopen://first"));
			const FString SecondUrl(TEXT("mpcevreopen://second"));
			Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevreopen://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The first open starts"), MediaPlayer->OpenSource(Rig.MakeSource(FirstUrl)));
			Rig.Tick(2);
			Events.Reset();

			TestTrue(TEXT("The second open starts"), MediaPlayer->OpenSource(Rig.MakeSource(SecondUrl)));
			Rig.Tick(2);

			TestEqualSensitive(TEXT("Opening over open media reports the close of the first, then the open of the second"), Events.Join(), TEXT("Closed,TracksChanged,Opened:") + SecondUrl);
			TestEqualSensitive(TEXT("The second media is open"), MediaPlayer->GetUrl(), SecondUrl);
		});

		It(TEXT("PauseAndPlayReportSuspendedAndResumedOncePerChange"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevpause://clip"));
			Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevpause://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			Rig.Tick(2);
			Events.Reset();

			TestTrue(TEXT("Play is accepted"), MediaPlayer->Play());
			Rig.Tick();
			TestTrue(TEXT("Play while playing is accepted"), MediaPlayer->Play());
			Rig.Tick();
			TestTrue(TEXT("Pause is accepted"), MediaPlayer->Pause());
			Rig.Tick();
			TestTrue(TEXT("Pause while paused is accepted"), MediaPlayer->Pause());
			Rig.Tick();
			TestTrue(TEXT("Play after pause is accepted"), MediaPlayer->Play());
			Rig.Tick();

			TestEqual(TEXT("Each change of playback is reported once, repeated requests are not"), Events.Join(), FString(TEXT("Resumed,Suspended,Resumed")));
			TestTrue(TEXT("The media plays"), MediaPlayer->IsPlaying());
		});

		It(TEXT("PlayOnOpenStartsPlaybackOnce"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevplayonopen://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevplayonopen://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ true);
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			TestTrue(TEXT("The open starts"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			Rig.Tick(3);

			TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestValid(TEXT("The fake player plays the media"), FakePlayer))
			{
				return;
			}
			TestEqual(TEXT("Play on open asks the player to play once"), FakePlayer->RateRequests.Num(), 1);
			TestTrue(TEXT("... at the normal rate"), (FakePlayer->RateRequests.Num() == 1) && (FakePlayer->RateRequests[0] == 1.0f));
			TestTrue(TEXT("The media plays"), MediaPlayer->IsPlaying());
			TestEqual(TEXT("Playback start is reported once"), Events.Count(TEXT("Resumed")), 1);
		});

		It(TEXT("RejectedOpenReturnsFalseWithoutEvents"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString Url(TEXT("mpcevrejected://clip"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevrejected://"));
			Factory.PlayerConfig.RejectedUrls.Add(Url);
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			// The player's own refusal, not a failure to create the player (Reason=CreateFailed).
			AddExpectedMessagePlain(TEXT("Player open rejected (Reason=PlayerOpenFailed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			TestFalse(TEXT("OpenSource returns false when the player refuses the media"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			Rig.Tick(3);

			TestEqual(TEXT("A refused open reports no event: the caller already knows"), Events.Join(), FString());
			TestTrue(TEXT("The player has no media"), MediaPlayer->GetUrl().IsEmpty());
			TestFalse(TEXT("Nothing plays"), MediaPlayer->IsPlaying());
		});

		It(TEXT("ReopenInSameFrameReportsOneOpened"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			const FString FirstUrl(TEXT("mpcevreopensameframe://first"));
			const FString SecondUrl(TEXT("mpcevreopensameframe://second"));
			Rig.AddFactory(FName("MpcEventsPlayer"), TEXT("mpcevreopensameframe://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);

			// The first media is replaced before the frame that would have reported its open.
			TestTrue(TEXT("The first open starts"), MediaPlayer->OpenSource(Rig.MakeSource(FirstUrl)));
			TestTrue(TEXT("The second open starts"), MediaPlayer->OpenSource(Rig.MakeSource(SecondUrl)));
			Rig.Tick(3);

			TestEqual(TEXT("Only the media that is open is reported as opened"), Events.Count(TEXT("Opened:")), 1);
			TestEqual(TEXT("... with its own URL"), Events.Count(TEXT("Opened:") + SecondUrl), 1);
			TestEqualSensitive(TEXT("The second media is open"), MediaPlayer->GetUrl(), SecondUrl);
			AddInfo(FString::Printf(TEXT("Events: %s"), *Events.Join()));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
