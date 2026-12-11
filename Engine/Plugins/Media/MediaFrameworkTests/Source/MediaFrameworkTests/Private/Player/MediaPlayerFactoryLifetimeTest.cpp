// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProperties.h"
#include "IMediaModule.h"
#include "IMediaPlayer.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlayerTestEventRecorder.h"
#include "MediaPlayerTestFakes.h"
#include "MediaSoundComponent.h"
#include "MediaTexture.h"
#include "RenderingThread.h"
#include "StreamMediaSource.h"
#include "Templates/SharedPointer.h"
#include "UObject/GarbageCollection.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"


BEGIN_DEFINE_SPEC(FMediaPlayerFactoryLifetimeSpec, "Media.Player.Contract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FMediaPlayerFactoryLifetimeSpec)


void FMediaPlayerFactoryLifetimeSpec::Define()
{
	using namespace UE::MediaTestSupport;

	Describe(TEXT("Factory"), [this]()
	{
		It(TEXT("CanPlayUrlOnlyAsksTheDesiredPlayer"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FName PlayerNameB("MpcDesiredPlayerB");
			FFakePlayerFactory& FactoryA = Rig.AddFactory(FName("MpcDesiredPlayerA"), TEXT("mpcdesireda://"));
			Rig.AddFactory(PlayerNameB, TEXT("mpcdesiredb://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			MediaPlayer->SetDesiredPlayerName(PlayerNameB);

			// An open only tries the desired player, so CanPlayUrl must give the answer the open will.
			TestTrue(TEXT("CanPlayUrl accepts a URL the desired player plays"), MediaPlayer->CanPlayUrl(TEXT("mpcdesiredb://clip")));
			TestFalse(TEXT("CanPlayUrl rejects a URL only another player plays, as opening it would fail"), MediaPlayer->CanPlayUrl(TEXT("mpcdesireda://clip")));
			TestEqual(TEXT("CanPlayUrl does not ask players other than the desired one"), FactoryA.NumCanPlayUrlCalls, 0);
		});

		It(TEXT("CreateFailureFailsTheOpenAndTheNextOpenRecovers"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcCreateFailPlayer"), TEXT("mpccreatefail://"));
			Factory.NumCreateFailures = 1;
			AddExpectedMessagePlain(TEXT("Player open rejected"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);
			const FString Url(TEXT("mpccreatefail://clip"));
			UStreamMediaSource* Source = Rig.MakeSource(Url);

			TestFalse(TEXT("OpenSource fails when the plug-in cannot create a player"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("A failed creation raises no event"), Events.Join(), FString());
			TestTrue(TEXT("A failed creation leaves no URL"), MediaPlayer->GetUrl().IsEmpty());
			TestFalse(TEXT("A failed creation leaves no native player"), MediaPlayer->GetPlayerFacade()->GetPlayer().IsValid());

			TestTrue(TEXT("The next OpenSource succeeds"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("The next open is reported once"), Events.Count(TEXT("Opened:") + Url), 1);
			TestEqualSensitive(TEXT("The media player has the URL of the next open"), MediaPlayer->GetUrl(), Url);
			TestEqual(TEXT("The next open asks the plug-in for a new player"), Factory.NumCreatePlayerCalls, 2);
		});

		It(TEXT("DesiredPlayerOverridesScoreAndMissingDesiredPlayerFailsTheOpen"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FName PlayerNameA("MpcScorePlayerA");
			const FName PlayerNameB("MpcScorePlayerB");
			FFakePlayerFactory& FactoryA = Rig.AddFactory(PlayerNameA, TEXT("mpcscore://"), 100);
			FFakePlayerFactory& FactoryB = Rig.AddFactory(PlayerNameB, TEXT("mpcscore://"), 50);
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UStreamMediaSource* Source = Rig.MakeSource(TEXT("mpcscore://clip"));

			TestTrue(TEXT("OpenSource succeeds"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("Without a desired player, the highest score creates the player"), MediaPlayer->GetPlayerName().ToString(), PlayerNameA.ToString());
			TestEqual(TEXT("A lower score is not asked to create a player"), FactoryB.NumCreatePlayerCalls, 0);

			MediaPlayer->SetDesiredPlayerName(PlayerNameB);
			TestTrue(TEXT("OpenSource with a desired player succeeds"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("The desired player creates the player despite its lower score"), MediaPlayer->GetPlayerName().ToString(), PlayerNameB.ToString());
			TestEqual(TEXT("The desired player is asked once"), FactoryB.NumCreatePlayerCalls, 1);

			AddExpectedError(TEXT("Could not find desired player"), EAutomationExpectedErrorFlags::Contains, 1);
			MediaPlayer->SetDesiredPlayerName(FName("MpcNoSuchPlayer"));
			TestFalse(TEXT("OpenSource fails when the desired player is not installed, rather than falling back to another"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("No other player is created in place of the missing one (A)"), FactoryA.NumCreatePlayerCalls, 1);
			TestEqual(TEXT("No other player is created in place of the missing one (B)"), FactoryB.NumCreatePlayerCalls, 1);
			TestTrue(TEXT("The failed open leaves no URL"), MediaPlayer->GetUrl().IsEmpty());
		});

		It(TEXT("HighestScoreOnTheRunningPlatformCreatesThePlayer"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FName PlayerNameA("MpcPlatformPlayerA");
			const FName PlayerNameB("MpcPlatformPlayerB");
			Rig.AddFactory(PlayerNameA, TEXT("mpcplatform://"), 80);
			FFakePlayerFactory& FactoryB = Rig.AddFactory(PlayerNameB, TEXT("mpcplatform://"), 100);
			FFakePlayerFactory& FactoryC = Rig.AddFactory(FName("MpcPlatformPlayerC"), TEXT("mpcplatform://"), 50);
			FactoryB.Platforms.Reset();
			FactoryB.Platforms.Add(TEXT("MpcNotThisPlatform"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UStreamMediaSource* Source = Rig.MakeSource(TEXT("mpcplatform://clip"));

			TestTrue(TEXT("OpenSource succeeds"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("The highest score among the players for this platform creates the player"), MediaPlayer->GetPlayerName().ToString(), PlayerNameA.ToString());
			TestEqual(TEXT("A player for another platform is not used, whatever its score"), FactoryB.NumCreatePlayerCalls, 0);
			TestEqual(TEXT("A lower score is not used"), FactoryC.NumCreatePlayerCalls, 0);

			// The platform, not the score, kept that player out: it wins once it supports this platform.
			FactoryB.Platforms.Reset();
			FactoryB.Platforms.Add(FString(FPlatformProperties::IniPlatformName()));
			TestTrue(TEXT("OpenSource succeeds again"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("Once it supports this platform, the highest score creates the player"), MediaPlayer->GetPlayerName().ToString(), PlayerNameB.ToString());
		});

		It(TEXT("ReopenWithAnotherFactoryReplacesTheNativePlayer"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FName PlayerNameB("MpcReplacePlayerB");
			FFakePlayerFactory& FactoryA = Rig.AddFactory(FName("MpcReplacePlayerA"), TEXT("mpcreplacea://"));
			FFakePlayerFactory& FactoryB = Rig.AddFactory(PlayerNameB, TEXT("mpcreplaceb://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);
			const FString UrlB(TEXT("mpcreplaceb://clip"));

			TestTrue(TEXT("OpenSource on the first plug-in succeeds"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("mpcreplacea://clip"))));
			Rig.Tick(2);
			const TWeakPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> PlayerA = FactoryA.LastPlayer;
			TestTrue(TEXT("The first plug-in creates the native player"), PlayerA.IsValid());

			TestTrue(TEXT("OpenSource on the second plug-in succeeds"), MediaPlayer->OpenSource(Rig.MakeSource(UrlB)));
			Rig.Tick(2);
			{
				const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> PlayerB = FactoryB.LastPlayer.Pin();
				TestTrue(TEXT("The second plug-in's player plays the new media"), PlayerB.IsValid() && (MediaPlayer->GetPlayerFacade()->GetPlayer().Get() == static_cast<IMediaPlayer*>(PlayerB.Get())));
			}
			TestEqual(TEXT("The player name is the second plug-in's"), MediaPlayer->GetPlayerName().ToString(), PlayerNameB.ToString());
			TestFalse(TEXT("The first plug-in's player is released"), PlayerA.IsValid());

			const int32 ClosedIndex = Events.Events.Find(FString(TEXT("Closed")));
			const FString OpenedB = TEXT("Opened:") + UrlB;
			const int32 OpenedIndex = Events.Events.IndexOfByPredicate([&OpenedB](const FString& Event)
			{
				return Event.Equals(OpenedB, ESearchCase::CaseSensitive);
			});
			TestTrue(TEXT("The first media is reported closed before the second is reported open"), (ClosedIndex != INDEX_NONE) && (OpenedIndex != INDEX_NONE) && (ClosedIndex < OpenedIndex));
		});
	});

	Describe(TEXT("Lifetime"), [this]()
	{
		It(TEXT("CloseInsideOpenedHandlerLeavesPlayerClosed"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			Rig.AddFactory(FName("MpcCloseInOpenedPlayer"), TEXT("mpccloseinopened://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ true);
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);
			const FString Url(TEXT("mpccloseinopened://clip"));
			Events.OnEvent = [MediaPlayer](const FString& InEvent)
			{
				if (InEvent.StartsWith(TEXT("Opened:")))
				{
					MediaPlayer->Close();
				}
			};

			// Play on open can still ask the closed player to play; the player refuses and the facade logs a warning.
			AddExpectedMessagePlain(TEXT("Playback rate change failed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
			TestTrue(TEXT("OpenSource succeeds"), MediaPlayer->OpenSource(Rig.MakeSource(Url)));
			Rig.Tick(3);
			Events.OnEvent = nullptr;

			TestTrue(TEXT("Closing from the opened handler leaves no URL"), MediaPlayer->GetUrl().IsEmpty());
			TestFalse(TEXT("Play on open does not start media closed by the opened handler"), MediaPlayer->IsPlaying());
			TestEqual(TEXT("No playback is reported for media closed by the opened handler"), Events.Count(TEXT("Resumed")), 0);
			TestEqualSensitive(TEXT("The events are the open, then the close"), Events.Join(), FString(TEXT("TracksChanged,Opened:")) + Url + TEXT(",Closed"));
		});

		// Disabled: GetPlayerName dereferences the factory of an unregistered plug-in and crashes. Enable it with the fix.
		xIt(TEXT("FactoryUnregisteredWhilePlayerIsAliveThenReopen"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& FactoryA = Rig.AddFactory(FName("MpcUnloadPlayerA"), TEXT("mpcunload://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);
			UStreamMediaSource* Source = Rig.MakeSource(TEXT("mpcunload://clip"));

			TestTrue(TEXT("OpenSource succeeds"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);

			// A plug-in can unregister its factory while one of its players is alive, for example when its module shuts down
			// first.
			Rig.UnregisterFactory(FactoryA);
			TestTrue(TEXT("A player whose plug-in is gone has no player name"), MediaPlayer->GetPlayerName().IsNone());

			const FName PlayerNameB("MpcUnloadPlayerB");
			FFakePlayerFactory& FactoryB = Rig.AddFactory(PlayerNameB, TEXT("mpcunload://"));
			TestTrue(TEXT("Reopening with another installed plug-in succeeds"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("The reopen is reported"), Events.Count(TEXT("Opened:")), 2);
			TestEqual(TEXT("The installed plug-in plays the reopened media"), MediaPlayer->GetPlayerName().ToString(), PlayerNameB.ToString());
			TestEqual(TEXT("The installed plug-in creates one player"), FactoryB.NumCreatePlayerCalls, 1);
		});

		It(TEXT("OpenInsideClosedHandlerOpensTheNewMedia"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			Rig.AddFactory(FName("MpcReenterPlayer"), TEXT("mpcreenter://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder* Events = &Rig.GetEvents(MediaPlayer);
			const FString SecondUrl(TEXT("mpcreenter://second"));
			UStreamMediaSource* SecondSource = Rig.MakeSource(SecondUrl);

			TestTrue(TEXT("OpenSource succeeds"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("mpcreenter://first"))));
			Rig.Tick(2);

			Events->OnEvent = [MediaPlayer, SecondSource, Events](const FString& InEvent)
			{
				if ((InEvent == TEXT("Closed")) && (Events->Count(TEXT("Closed")) == 1))
				{
					MediaPlayer->OpenSource(SecondSource);
				}
			};
			MediaPlayer->Close();
			Rig.Tick(3);
			Events->OnEvent = nullptr;

			TestEqualSensitive(TEXT("The media opened from the closed handler is open"), MediaPlayer->GetUrl(), SecondUrl);
			TestTrue(TEXT("The media opened from the closed handler plays"), MediaPlayer->IsPlaying());

			FString LastOpened;
			for (const FString& Event : Events->Events)
			{
				if (Event.StartsWith(TEXT("Opened:")))
				{
					LastOpened = Event;
				}
			}
			TestEqualSensitive(TEXT("The last open reported is the new media's"), LastOpened, TEXT("Opened:") + SecondUrl);
		});

		It(TEXT("PlayerDestroyedWhileTextureAndSoundAreBound"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcDestroyBoundPlayer"), TEXT("mpcdestroybound://"));
			// The facade selects audio track 0 when the sound component attaches its sink. The fake reports one audio track, so
			// that selection does not fail.
			Factory.PlayerConfig.bHasAudioTrack = true;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			TestTrue(TEXT("OpenSource succeeds"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("mpcdestroybound://clip"))));
			Rig.Tick(2);

			// SetMediaPlayer attaches the video sample queue of the texture. With -nullrhi, UpdateResource creates no texture
			// resource, so the texture has no clock sink.
			TStrongObjectPtr<UMediaTexture> MediaTexture(NewObject<UMediaTexture>(GetTransientPackage()));
			MediaTexture->SetMediaPlayer(MediaPlayer);
			MediaTexture->UpdateResource();
			TStrongObjectPtr<UMediaSoundComponent> SoundComponent(NewObject<UMediaSoundComponent>(GetTransientPackage()));
			SoundComponent->SetMediaPlayer(MediaPlayer);
			// The component attaches its audio sample sink only while it is active. Activate() cannot start the synth without an
			// audio device (-NoSound), so the test sets the active flag directly.
			SoundComponent->SetActiveFlag(true);
			TestTrue(TEXT("The media sound component is active"), SoundComponent->IsActive());
			SoundComponent->AddClockSink();
			Rig.Tick(2);
			FlushRenderingCommands();
			{
				// The facade gives a track selection to the player only while a sink for that track type is attached (for audio,
				// the primary audio sink).
				const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> BoundPlayer = Factory.LastPlayer.Pin();
				TestTrue(TEXT("The video sample queue of the texture is attached, so the player has its video track selected"),
					BoundPlayer.IsValid() && (BoundPlayer->GetSelectedTrack(EMediaTrackType::Video) == 0));
				TestTrue(TEXT("The audio sink of the sound component is attached, so the player has its audio track selected"),
					BoundPlayer.IsValid() && (BoundPlayer->GetSelectedTrack(EMediaTrackType::Audio) == 0));
			}

			const TWeakObjectPtr<UMediaPlayer> WeakMediaPlayer(MediaPlayer);
			const TWeakObjectPtr<UMediaTexture> WeakMediaTexture(MediaTexture.Get());
			const TWeakObjectPtr<UMediaSoundComponent> WeakSoundComponent(SoundComponent.Get());
			const TWeakPtr<FMediaPlayerFacade, ESPMode::ThreadSafe> WeakFacade = MediaPlayer->GetPlayerFacade();
			const TWeakPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> WeakNativePlayer = Factory.LastPlayer;
			TestTrue(TEXT("The native player is alive while its media player is"), WeakNativePlayer.IsValid());

			// Garbage collection takes them all in no particular order, as when the level that holds them is torn down. The flush
			// runs the render commands that their destruction queued.
			Rig.ForgetMediaPlayer(MediaPlayer);
			MediaPlayer = nullptr;
			MediaTexture.Reset();
			SoundComponent.Reset();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			FlushRenderingCommands();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

			// The clocks that ticked them keep running after they are gone.
			Rig.Tick(3);
			IMediaModule& MediaModule = Rig.GetMediaModule();
			MediaModule.TickPreEngine();
			MediaModule.TickPostEngine();
			MediaModule.TickPostRender();
			FlushRenderingCommands();

			TestFalse(TEXT("The media player is destroyed"), WeakMediaPlayer.IsValid());
			TestFalse(TEXT("The media texture is destroyed"), WeakMediaTexture.IsValid());
			TestFalse(TEXT("The media sound component is destroyed"), WeakSoundComponent.IsValid());
			TestFalse(TEXT("No sink keeps the player facade alive"), WeakFacade.IsValid());
			TestFalse(TEXT("No sink keeps the native player alive"), WeakNativePlayer.IsValid());
		});

		It(TEXT("TwoPlayersOnOneSourceAreIndependent"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcTwoPlayersPlayer"), TEXT("mpctwoplayers://"));
			const FString Url(TEXT("mpctwoplayers://clip"));
			UStreamMediaSource* Source = Rig.MakeSource(Url);
			UMediaPlayer* FirstPlayer = Rig.CreateMediaPlayer();
			UMediaPlayer* SecondPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& FirstEvents = Rig.GetEvents(FirstPlayer);
			UMediaPlayerTestEventRecorder& SecondEvents = Rig.GetEvents(SecondPlayer);

			TestTrue(TEXT("The first media player opens the source"), FirstPlayer->OpenSource(Source));
			TestTrue(TEXT("The second media player opens the same source"), SecondPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("Each media player gets its own native player"), Factory.NumCreatePlayerCalls, 2);
			{
				const TSharedPtr<IMediaPlayer, ESPMode::ThreadSafe> FirstNativePlayer = FirstPlayer->GetPlayerFacade()->GetPlayer();
				const TSharedPtr<IMediaPlayer, ESPMode::ThreadSafe> SecondNativePlayer = SecondPlayer->GetPlayerFacade()->GetPlayer();
				TestTrue(TEXT("The native players are distinct"), FirstNativePlayer.IsValid() && SecondNativePlayer.IsValid() && (FirstNativePlayer != SecondNativePlayer));
			}
			TestTrue(TEXT("The first media player plays"), FirstPlayer->IsPlaying());
			TestTrue(TEXT("The second media player plays"), SecondPlayer->IsPlaying());

			TestTrue(TEXT("Pause succeeds"), FirstPlayer->Pause());
			Rig.Tick();
			TestTrue(TEXT("Pausing the first media player pauses it"), FirstPlayer->IsPaused());
			TestTrue(TEXT("Pausing the first media player does not pause the second"), SecondPlayer->IsPlaying());
			TestEqual(TEXT("The first media player reports its pause"), FirstEvents.Count(TEXT("Suspended")), 1);
			TestEqual(TEXT("The second media player reports no pause"), SecondEvents.Count(TEXT("Suspended")), 0);

			FirstPlayer->Close();
			Rig.Tick(2);
			TestEqual(TEXT("The first media player reports its close"), FirstEvents.Count(TEXT("Closed")), 1);
			TestEqual(TEXT("The second media player reports no close"), SecondEvents.Count(TEXT("Closed")), 0);
			TestEqualSensitive(TEXT("The second media player keeps its media"), SecondPlayer->GetUrl(), Url);
			TestTrue(TEXT("The second media player keeps playing"), SecondPlayer->IsPlaying());
		});

		// Disabled: TickFetch crashes after a V1 player shuts down on close. Enable it with the fix.
		xIt(TEXT("V1PlayerShutDownOnCloseKeepsTicking"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcV1ShutdownPlayer"), TEXT("mpcv1shutdown://"));
			Factory.PlayerConfig.bUsePlaybackTimingV2 = false;
			Factory.PlayerConfig.bAllowShutdownOnClose = true;
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer();
			UMediaPlayerTestEventRecorder& Events = Rig.GetEvents(MediaPlayer);
			UStreamMediaSource* Source = Rig.MakeSource(TEXT("mpcv1shutdown://clip"));

			TestTrue(TEXT("OpenSource succeeds"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestTrue(TEXT("The V1 player plays"), MediaPlayer->IsPlaying());

			// A V1 player's close event is handled in the fetch stage, which goes on after the event destroyed the player.
			MediaPlayer->Close();
			Rig.Tick(3);
			TestFalse(TEXT("A player that allows it is shut down by its close event"), MediaPlayer->GetPlayerFacade()->GetPlayer().IsValid());
			TestTrue(TEXT("The close is the last event reported"), (Events.Events.Num() > 0) && (Events.Events.Last() == TEXT("Closed")));

			TestTrue(TEXT("Reopening after the shutdown succeeds"), MediaPlayer->OpenSource(Source));
			Rig.Tick(2);
			TestEqual(TEXT("The reopen is reported"), Events.Count(TEXT("Opened:")), 2);
			TestTrue(TEXT("The reopened media plays"), MediaPlayer->IsPlaying());
			TestEqual(TEXT("The reopen creates a new player"), Factory.NumCreatePlayerCalls, 2);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
