// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MediaPlayer.h"
#include "MediaPlayerTestEventRecorder.h"
#include "MediaPlayerTestFakes.h"
#include "MediaPlaylist.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"


namespace UE::MediaFrameworkTests::PlaylistPlayback
{
	/** Index of the first recorded event equal to InEvent, or INDEX_NONE. */
	int32 FindEvent(const UMediaPlayerTestEventRecorder& InRecorder, const FString& InEvent)
	{
		return InRecorder.Events.IndexOfByPredicate([&InEvent](const FString& Event)
		{
			return Event.Equals(InEvent, ESearchCase::CaseSensitive);
		});
	}

	/** Index of the first recorded event starting with InPrefix, or INDEX_NONE. */
	int32 FindEventWithPrefix(const UMediaPlayerTestEventRecorder& InRecorder, const FString& InPrefix)
	{
		return InRecorder.Events.IndexOfByPredicate([&InPrefix](const FString& Event)
		{
			return Event.StartsWith(InPrefix, ESearchCase::CaseSensitive);
		});
	}
}


BEGIN_DEFINE_SPEC(FMediaPlayerPlaylistPlaybackSpec, "Media.Player.Contract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FMediaPlayerPlaylistPlaybackSpec)


void FMediaPlayerPlaylistPlaybackSpec::Define()
{
	using namespace UE::MediaTestSupport;
	using namespace UE::MediaFrameworkTests::PlaylistPlayback;

	Describe(TEXT("Playlist"), [this]()
	{
		It(TEXT("EndReachedAdvancesToNextAndKeepsPlaying"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FString FirstUrl(TEXT("plpb-endreached://first"));
			const FString SecondUrl(TEXT("plpb-endreached://second"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("PlaylistEndReachedPlayer"), TEXT("plpb-endreached://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			UMediaPlayerTestEventRecorder& Recorder = Rig.GetEvents(MediaPlayer);

			const TArray<FString> Urls = { FirstUrl, SecondUrl };
			TestTrue(TEXT("The play list opens"), MediaPlayer->OpenPlaylist(Rig.MakePlaylist(Urls)));
			Rig.Tick(2);
			TestTrue(TEXT("Play is accepted once the first entry is open"), MediaPlayer->Play());
			Rig.Tick(2);
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestTrue(TEXT("The first entry plays"), FakePlayer.IsValid() && MediaPlayer->IsPlaying()))
			{
				return;
			}
			TestEqualSensitive(TEXT("The first entry is open before its end"), MediaPlayer->GetUrl(), FirstUrl);
			TestEqual(TEXT("The play list index is on the first entry before its end"), MediaPlayer->GetPlaylistIndex(), 0);

			Recorder.Reset();
			FakePlayer->ReachEnd();
			Rig.Tick(3);

			TestEqualSensitive(TEXT("The next entry is open"), MediaPlayer->GetUrl(), SecondUrl);
			TestEqual(TEXT("The play list index moved to the next entry"), MediaPlayer->GetPlaylistIndex(), 1);
			TestTrue(TEXT("Playback continues on the next entry"), MediaPlayer->IsPlaying());

			const int32 EndIndex = FindEvent(Recorder, TEXT("EndReached"));
			const int32 OpenedIndex = FindEvent(Recorder, TEXT("Opened:") + SecondUrl);
			const int32 ResumedIndex = FindEvent(Recorder, TEXT("Resumed"));
			TestTrue(FString::Printf(TEXT("EndReached is reported first, then the next entry's Opened, then Resumed (events: %s)"), *Recorder.Join()),
				(EndIndex == 0) && (OpenedIndex > EndIndex) && (ResumedIndex > OpenedIndex));
		});

		It(TEXT("LoopingPlaylistOfFailingEntriesStopsRetrying"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FString FirstUrl(TEXT("plpb-loopfail://bad1"));
			const FString SecondUrl(TEXT("plpb-loopfail://bad2"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("PlaylistLoopFailPlayer"), TEXT("plpb-loopfail://"));
			Factory.PlayerConfig.UrlsFailingOnNextTick.Add(FirstUrl);
			Factory.PlayerConfig.UrlsFailingOnNextTick.Add(SecondUrl);
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			const UMediaPlayerTestEventRecorder& Recorder = Rig.GetEvents(MediaPlayer);

			MediaPlayer->SetLooping(true);
			const TArray<FString> Urls = { FirstUrl, SecondUrl };
			TestTrue(TEXT("The play list opens"), MediaPlayer->OpenPlaylist(Rig.MakePlaylist(Urls)));

			// Each failure arrives on the player's next tick, so retrying without end shows as one more open per frame.
			Rig.Tick(20);

			int32 NumOpenCalls = 0;
			TArray<FString> TriedUrls;
			for (const TWeakPtr<FFakeMediaPlayer, ESPMode::ThreadSafe>& CreatedPlayer : Factory.CreatedPlayers)
			{
				if (const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = CreatedPlayer.Pin())
				{
					NumOpenCalls += FakePlayer->NumOpenCalls;
					TriedUrls.Append(FakePlayer->OpenedUrls);
				}
			}
			TestEqual(FString::Printf(TEXT("Each failing entry is reported once (events: %s)"), *Recorder.Join()), Recorder.Count(TEXT("OpenFailed:")), 2);
			TestEqual(TEXT("Each failing entry is opened once"), NumOpenCalls, 2);
			// OnMediaOpenFailed reports no URL, so the URLs come from the player.
			TestEqualSensitive(TEXT("Each entry is tried once, in play list order"), FString::Join(TriedUrls, TEXT(",")), FirstUrl + TEXT(",") + SecondUrl);
			TestTrue(TEXT("Nothing is left open"), MediaPlayer->GetUrl().IsEmpty());
		});

		It(TEXT("NextAndPreviousWrapAndKeepPlaying"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FString FirstUrl(TEXT("plpb-wrap://a"));
			const FString SecondUrl(TEXT("plpb-wrap://b"));
			const FString ThirdUrl(TEXT("plpb-wrap://c"));
			Rig.AddFactory(FName("PlaylistWrapPlayer"), TEXT("plpb-wrap://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);

			const TArray<FString> Urls = { FirstUrl, SecondUrl, ThirdUrl };
			TestTrue(TEXT("The play list opens"), MediaPlayer->OpenPlaylist(Rig.MakePlaylist(Urls)));
			Rig.Tick(2);
			TestTrue(TEXT("Play is accepted once the first entry is open"), MediaPlayer->Play());
			Rig.Tick(2);
			if (!TestTrue(TEXT("The first entry plays"), MediaPlayer->IsPlaying()))
			{
				return;
			}

			auto CheckEntry = [this, MediaPlayer](const TCHAR* InStep, const FString& InExpectedUrl, int32 InExpectedIndex)
			{
				TestEqualSensitive(FString::Printf(TEXT("%s: open entry"), InStep), *MediaPlayer->GetUrl(), *InExpectedUrl);
				TestEqual(FString::Printf(TEXT("%s: play list index"), InStep), MediaPlayer->GetPlaylistIndex(), InExpectedIndex);
				TestTrue(FString::Printf(TEXT("%s: playback continues"), InStep), MediaPlayer->IsPlaying());
			};

			TestTrue(TEXT("Next from the first entry"), MediaPlayer->Next());
			Rig.Tick(2);
			CheckEntry(TEXT("Next from the first entry"), SecondUrl, 1);

			TestTrue(TEXT("Next from the second entry"), MediaPlayer->Next());
			Rig.Tick(2);
			CheckEntry(TEXT("Next from the second entry"), ThirdUrl, 2);

			TestTrue(TEXT("Next from the last entry"), MediaPlayer->Next());
			Rig.Tick(2);
			CheckEntry(TEXT("Next from the last entry wraps to the first"), FirstUrl, 0);

			TestTrue(TEXT("Previous from the first entry"), MediaPlayer->Previous());
			Rig.Tick(2);
			CheckEntry(TEXT("Previous from the first entry wraps to the last"), ThirdUrl, 2);
		});

		It(TEXT("OpenFailedSkipsToNextEntry"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			const FString BadUrl(TEXT("plpb-skipfailed://bad"));
			const FString GoodUrl(TEXT("plpb-skipfailed://good"));
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("PlaylistSkipFailedPlayer"), TEXT("plpb-skipfailed://"));
			Factory.PlayerConfig.UrlsFailingOnNextTick.Add(BadUrl);
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			const UMediaPlayerTestEventRecorder& Recorder = Rig.GetEvents(MediaPlayer);

			const TArray<FString> Urls = { BadUrl, GoodUrl };
			TestTrue(TEXT("The play list opens"), MediaPlayer->OpenPlaylist(Rig.MakePlaylist(Urls)));
			Rig.Tick(4);

			TestEqualSensitive(TEXT("The entry after the failed one is open"), MediaPlayer->GetUrl(), GoodUrl);
			TestEqual(TEXT("The play list index moved past the failed entry"), MediaPlayer->GetPlaylistIndex(), 1);
			TestEqual(FString::Printf(TEXT("The failure is reported once (events: %s)"), *Recorder.Join()), Recorder.Count(TEXT("OpenFailed:")), 1);

			const int32 FailedIndex = FindEventWithPrefix(Recorder, TEXT("OpenFailed:"));
			const int32 OpenedIndex = FindEvent(Recorder, TEXT("Opened:") + GoodUrl);
			TestTrue(FString::Printf(TEXT("OpenFailed is reported before the next entry's Opened (events: %s)"), *Recorder.Join()),
				(FailedIndex != INDEX_NONE) && (OpenedIndex > FailedIndex));
		});

		It(TEXT("ShuffleReachesEveryEntry"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}

			Rig.AddFactory(FName("PlaylistShufflePlayer"), TEXT("plpb-shuffle://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ false);
			MediaPlayer->Shuffle = true;

			const TArray<FString> Urls = { FString(TEXT("plpb-shuffle://a")), FString(TEXT("plpb-shuffle://b")), FString(TEXT("plpb-shuffle://c")) };
			TestTrue(TEXT("The play list opens"), MediaPlayer->OpenPlaylist(Rig.MakePlaylist(Urls)));
			Rig.Tick();

			// A fair shuffle misses one of three entries in 60 picks about once in 10^10 runs. A shuffle that never picks the
			// last entry fails on every run.
			TArray<bool> PickedEntries;
			PickedEntries.Init(false, Urls.Num());
			for (int32 Pick = 0; Pick < 60; ++Pick)
			{
				if (!TestTrue(TEXT("Shuffled Next opens an entry"), MediaPlayer->Next()))
				{
					break;
				}
				Rig.Tick();

				const int32 Index = MediaPlayer->GetPlaylistIndex();
				if (!TestTrue(FString::Printf(TEXT("Shuffled Next gives a valid play list index (pick %d, index %d)"), Pick, Index), PickedEntries.IsValidIndex(Index)))
				{
					break;
				}
				if (!TestEqualSensitive(FString::Printf(TEXT("Shuffled Next opens the entry at its index (pick %d, index %d)"), Pick, Index), *MediaPlayer->GetUrl(), *Urls[Index]))
				{
					break;
				}
				PickedEntries[Index] = true;
			}

			FString MissedEntries;
			for (int32 Index = 0; Index < PickedEntries.Num(); ++Index)
			{
				if (!PickedEntries[Index])
				{
					MissedEntries += FString::Printf(TEXT("%s%d"), MissedEntries.IsEmpty() ? TEXT("") : TEXT(", "), Index);
				}
			}
			TestTrue(FString::Printf(TEXT("Shuffled Next reaches every entry (never picked: %s)"), *MissedEntries), MissedEntries.IsEmpty());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
