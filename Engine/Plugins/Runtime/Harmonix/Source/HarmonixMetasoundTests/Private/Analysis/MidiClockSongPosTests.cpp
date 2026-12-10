// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		bool bDiscontinuous, FJumpCounts JumpCounts = {})
	{
		const int32 Tick = FMath::RoundToInt32(Maps.SecondsToTick(static_cast<float>(SongSeconds)));
		FMidiClockSongPositionHistory::FScopedItemWriteRef Slot = History.Positions.GetNextAtomicWriteSlot();
		Slot->UpToTick = Tick;
		Slot->TempoMapTick = Tick;
		Slot->CurrentSpeed = 1.0f;
		Slot->CurrentTransportState = HarmonixMetasound::EMusicPlayerTransportState::Playing;
		Slot->AnchorPlatformTime = PlatformTime;
		Slot->bDiscontinuous = bDiscontinuous;
		Slot->JumpCounts = JumpCounts;
		return Maps.TickToSeconds(Tick);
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
			OldSong[0] = WriteEntry(History, Maps, 100.00, 10.00, true);
			OldSong[1] = WriteEntry(History, Maps, 100.05, 10.05, false);
			OldSong[2] = WriteEntry(History, Maps, 100.10, 10.10, false);
			WriteEntry(History, Maps, 0.0, 10.12, false);  // the seek's pre-jump entry, last of the old timeline
			NewSong[0] = WriteEntry(History, Maps, 100.15, 30.00, true, { 1, 0 });
			NewSong[1] = WriteEntry(History, Maps, 100.20, 30.05, false, { 1, 0 });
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
		FMidiClockSongPosTestSeekCount,
		"Harmonix.Metasound.Analysis.MidiClockSongPos.SeekCountFollowsTheTimeline",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiClockSongPosTestSeekCount::RunTest(const FString&)
	{
		const FSeekHistory H;

		const TOptional<FAnchoredSongTime> BeforeSeek = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.075);
		UTEST_TRUE("Answer before the seek", BeforeSeek.IsSet());
		UTEST_EQUAL_TOLERANCE("Lerps between old anchors", BeforeSeek->TempoMapSeconds, (H.OldSong[1] + H.OldSong[2]) / 2.0, Tolerance);
		UTEST_TRUE("Old timeline is generation 0", BeforeSeek->JumpCounts.Seek == 0);

		const TOptional<FAnchoredSongTime> AfterSeek = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.17);
		UTEST_TRUE("Answer after the seek", AfterSeek.IsSet());
		UTEST_EQUAL_TOLERANCE("Lerps between new anchors", AfterSeek->TempoMapSeconds,
			FMath::Lerp(H.NewSong[0], H.NewSong[1], 0.4), Tolerance);
		UTEST_TRUE("New timeline is generation 1", AfterSeek->JumpCounts.Seek == 1);

		// A clock lagging by 50ms looks at 100.12, before the seek anchor, so it is still on the old timeline.
		const TOptional<FAnchoredSongTime> Lagged = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.17, -0.05);
		UTEST_TRUE("Answer for the lagged clock", Lagged.IsSet());
		UTEST_EQUAL_TOLERANCE("Extrapolates the old timeline", Lagged->TempoMapSeconds, H.OldSong[2] + 0.02, Tolerance);
		UTEST_TRUE("Lagged clock has not seen the seek yet", Lagged->JumpCounts.Seek == 0);

		const TOptional<FAnchoredSongTime> LaggedLater = H.History.GetSongTimeAtPlatformTime(H.Maps, 100.21, -0.05);
		UTEST_TRUE("Lagged clock answers later on", LaggedLater.IsSet());
		UTEST_TRUE("Lagged clock sees the seek once it reaches it", LaggedLater->JumpCounts.Seek == 1);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiClockSongPosTestLoopCount,
		"Harmonix.Metasound.Analysis.MidiClockSongPos.LoopCountFollowsTheTimeline",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiClockSongPosTestLoopCount::RunTest(const FString&)
	{
		// Two anchors, a loop, then two more on the next pass. Only the count marks the loop here, so no jump back.
		const FSongMaps Maps{ 120.0f, 4, 4 };
		FMidiClockSongPositionHistory History{ 64 };
		WriteEntry(History, Maps, 100.00, 8.00, true);
		WriteEntry(History, Maps, 100.05, 8.05, false);
		WriteEntry(History, Maps, 0.0, 8.10, false);  // the loop's pre-jump entry
		WriteEntry(History, Maps, 100.10, 8.10, true, { 0, 1 });
		WriteEntry(History, Maps, 100.15, 8.15, false, { 0, 1 });

		const TOptional<FAnchoredSongTime> BeforeLoop = History.GetSongTimeAtPlatformTime(Maps, 100.06);
		const TOptional<FAnchoredSongTime> AfterLoop = History.GetSongTimeAtPlatformTime(Maps, 100.12);
		const TOptional<FAnchoredSongTime> Lagged = History.GetSongTimeAtPlatformTime(Maps, 100.12, -0.05);
		UTEST_TRUE("Answers", BeforeLoop.IsSet() && AfterLoop.IsSet() && Lagged.IsSet());
		UTEST_TRUE("First pass is loop 0", BeforeLoop->JumpCounts.Loop == 0);
		UTEST_TRUE("Next pass is loop 1", AfterLoop->JumpCounts.Loop == 1);
		UTEST_TRUE("A lagged clock has not reached the loop yet", Lagged->JumpCounts.Loop == 0);
		UTEST_TRUE("Loops leave the seek count alone", AfterLoop->JumpCounts.Seek == 0);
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

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiClockSongPosTestBeforeFirstAnchor,
		"Harmonix.Metasound.Analysis.MidiClockSongPos.BeforeTheFirstAnchorHasNoAnswer",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiClockSongPosTestBeforeFirstAnchor::RunTest(const FString&)
	{
		const FSeekHistory H;
		UTEST_FALSE("Before the first anchor, no answer", H.History.GetSongTimeAtPlatformTime(H.Maps, 99.99).IsSet());
		UTEST_FALSE("Nor for a clock lagging back to then", H.History.GetSongTimeAtPlatformTime(H.Maps, 100.03, -0.05).IsSet());
		UTEST_TRUE("At the first anchor, one", H.History.GetSongTimeAtPlatformTime(H.Maps, 100.00).IsSet());
		return true;
	}
}

#endif
