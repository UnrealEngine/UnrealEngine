// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Analysis/MidiClockSongPos.h"
#include "HarmonixMidi/SongMaps.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace HarmonixMetasoundTests::MidiClockSongPos
{
	using namespace HarmonixMetasound::Analysis;

	// Writes one playing entry at SongSeconds, an anchor at PlatformTime unless that is zero.
	// Returns the song seconds the lookup will read back, which the tick grid rounds.
	double WriteEntry(FMidiClockSongPositionHistory& History, const FSongMaps& Maps, double PlatformTime, double SongSeconds,
		bool bDiscontinuous, uint32 SeekGeneration)
	{
		const int32 Tick = FMath::RoundToInt32(Maps.MsToTick(static_cast<float>(SongSeconds * 1000.0)));
		FMidiClockSongPositionHistory::FScopedItemWriteRef Slot = History.Positions.GetNextAtomicWriteSlot();
		Slot->UpToTick = Tick;
		Slot->TempoMapTick = Tick;
		Slot->CurrentSpeed = 1.0f;
		Slot->CurrentTransportState = HarmonixMetasound::EMusicPlayerTransportState::Playing;
		Slot->AnchorPlatformTime = PlatformTime;
		Slot->bDiscontinuous = bDiscontinuous;
		Slot->SeekGeneration = SeekGeneration;
		return Maps.TickToMs(static_cast<float>(Tick)) / 1000.0;
	}

	// Three anchors 50ms apart, a seek from song time 10.1 to 30, then two more anchors on the new timeline.
	struct FSeekHistory
	{
		FSongMaps Maps{ 120.0f, 4, 4 };
		FMidiClockSongPositionHistory History{ 64 };
		double OldSong[3];
		double NewSong[2];

		FSeekHistory()
		{
			OldSong[0] = WriteEntry(History, Maps, 100.00, 10.00, true, 0);
			OldSong[1] = WriteEntry(History, Maps, 100.05, 10.05, false, 0);
			OldSong[2] = WriteEntry(History, Maps, 100.10, 10.10, false, 0);
			WriteEntry(History, Maps, 0.0, 10.12, false, 0);  // the seek's pre-jump entry, last of the old timeline
			NewSong[0] = WriteEntry(History, Maps, 100.15, 30.00, true, 1);
			NewSong[1] = WriteEntry(History, Maps, 100.20, 30.05, false, 1);
		}
	};

	constexpr double Tolerance = 1e-6;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiClockSongPosTestEmpty,
		"Harmonix.Metasound.Analysis.MidiClockSongPos.EmptyHistoryHasNoAnswer",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiClockSongPosTestEmpty::RunTest(const FString&)
	{
		const FSongMaps Maps{ 120.0f, 4, 4 };
		const FMidiClockSongPositionHistory History{ 16 };
		UTEST_FALSE("No anchors, no answer", History.GetSongTimeAtPlatformTime(Maps, 100.0).IsSet());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiClockSongPosTestSeekGeneration,
		"Harmonix.Metasound.Analysis.MidiClockSongPos.SeekGenerationFollowsTheTimeline",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiClockSongPosTestSeekGeneration::RunTest(const FString&)
	{
		const FSeekHistory H;

		const TOptional<FAnchoredSongTime> BeforeSeek = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.075);
		UTEST_TRUE("Answer before the seek", BeforeSeek.IsSet());
		UTEST_EQUAL_TOLERANCE("Lerps between old anchors", BeforeSeek->TempoMapSeconds, (H.OldSong[1] + H.OldSong[2]) / 2.0, Tolerance);
		UTEST_TRUE("Old timeline is generation 0", BeforeSeek->SeekGeneration == 0);

		const TOptional<FAnchoredSongTime> AfterSeek = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.17);
		UTEST_TRUE("Answer after the seek", AfterSeek.IsSet());
		UTEST_EQUAL_TOLERANCE("Lerps between new anchors", AfterSeek->TempoMapSeconds,
			FMath::Lerp(H.NewSong[0], H.NewSong[1], 0.4), Tolerance);
		UTEST_TRUE("New timeline is generation 1", AfterSeek->SeekGeneration == 1);

		// A clock lagging by 50ms looks at 100.12, before the seek anchor, so it is still on the old timeline.
		const TOptional<FAnchoredSongTime> Lagged = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.17, -0.05);
		UTEST_TRUE("Answer for the lagged clock", Lagged.IsSet());
		UTEST_EQUAL_TOLERANCE("Extrapolates the old timeline", Lagged->TempoMapSeconds, H.OldSong[2] + 0.02, Tolerance);
		UTEST_TRUE("Lagged clock has not seen the seek yet", Lagged->SeekGeneration == 0);

		const TOptional<FAnchoredSongTime> LaggedLater = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.21, -0.05);
		UTEST_TRUE("Lagged clock answers later on", LaggedLater.IsSet());
		UTEST_TRUE("Lagged clock sees the seek once it reaches it", LaggedLater->SeekGeneration == 1);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiClockSongPosTestLookahead,
		"Harmonix.Metasound.Analysis.MidiClockSongPos.LookaheadIsNotCappedButAStaleStreamIs",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiClockSongPosTestLookahead::RunTest(const FString&)
	{
		const FSeekHistory H;
		const double Newest = H.NewSong[1];

		// Fresh data, half a second ahead: projects the whole way rather than stopping at the 250ms cap.
		const TOptional<FAnchoredSongTime> Ahead = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.21, 0.5);
		UTEST_TRUE("Answer ahead", Ahead.IsSet());
		UTEST_EQUAL_TOLERANCE("Lookahead projects in full", Ahead->TempoMapSeconds, Newest + 0.51, Tolerance);

		// Stale data: now is 800ms past the newest anchor, so the position holds 250ms past it.
		const TOptional<FAnchoredSongTime> Stale = H.History.GetSongTimeAtPlatformTime(H.Maps, 101.0);
		UTEST_TRUE("Answer when stale", Stale.IsSet());
		UTEST_EQUAL_TOLERANCE("Stale stream holds at the cap", Stale->TempoMapSeconds, Newest + 0.25, Tolerance);

		// And a lookahead clock on that stale stream stays its offset ahead of the held position.
		const TOptional<FAnchoredSongTime> StaleAhead = H.History.GetSongTimeAtPlatformTime(H.Maps, 101.0, 0.1);
		UTEST_TRUE("Answer when stale, ahead", StaleAhead.IsSet());
		UTEST_EQUAL_TOLERANCE("Lookahead rides on the held position", StaleAhead->TempoMapSeconds, Newest + 0.35, Tolerance);
		return true;
	}
}

#endif
