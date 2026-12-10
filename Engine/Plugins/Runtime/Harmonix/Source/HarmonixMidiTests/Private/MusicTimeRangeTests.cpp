// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "HarmonixMidi/MidiFile.h"
#include "HarmonixMidi/MusicTimeRange.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace HarmonixMidiTests::MusicTimeRangeTests
{
	using namespace Harmonix;

	/** Every fixture runs at 120bpm, so a quarter note is half a second. */
	constexpr double SecondsPerQuarterNote = 0.5;

	/** Seconds are derived through the tempo map, so compare them with a tolerance. */
	constexpr double Tolerance = 0.001;

	/**
	 * Song maps with one time signature and one tempo at the very start, and no count-in,
	 * so bar 1 is at tick 0.
	 */
	TSharedPtr<FMidiFileData> BuildMaps(int32 Numerator, int32 Denominator)
	{
		TSharedPtr<FMidiFileData> MidiData = MakeShared<FMidiFileData>();
		check(MidiData);

		MidiData->SongMaps.EmptyAllMaps();
		MidiData->Tracks.Empty();

		MidiData->Tracks.Add(FMidiTrack(TEXT("conductor")));
		MidiData->Tracks[0].AddEvent(FMidiEvent(0, FMidiMsg(Numerator, Denominator)));
		MidiData->SongMaps.AddTimeSignatureAtBarIncludingCountIn(0, Numerator, Denominator);
		const int32 MidiTempo = Harmonix::Midi::Constants::BPMToMidiTempo(120.0f);
		MidiData->Tracks[0].AddEvent(FMidiEvent(0, FMidiMsg(MidiTempo)));
		MidiData->SongMaps.AddTempoInfoPoint(MidiTempo, 0);
		MidiData->Tracks[0].Sort();
		MidiData->ConformToLength(std::numeric_limits<int32>::max());

		return MidiData;
	}

	/**
	 * As BuildMaps, but the meter changes at ChangeAtBar (a music timestamp bar, so bar 5 is the
	 * fifth bar of the song). Ranges that cross the change are the only ones that can tell a
	 * re-deriving conversion apart from one that assumes the meter at the start holds throughout.
	 */
	TSharedPtr<FMidiFileData> BuildMapsWithMeterChange(
		int32 FirstNumerator, int32 FirstDenominator,
		int32 ChangeAtBar,
		int32 SecondNumerator, int32 SecondDenominator)
	{
		TSharedPtr<FMidiFileData> MidiData = BuildMaps(FirstNumerator, FirstDenominator);

		// AddTimeSignatureAtBarIncludingCountIn takes a 0-based bar and accumulates from the last
		// point, so this has to be added after the first one and there is no count-in to offset.
		const int32 ChangeAtBarIndex = ChangeAtBar - 1;
		MidiData->SongMaps.AddTimeSignatureAtBarIncludingCountIn(ChangeAtBarIndex, SecondNumerator, SecondDenominator);

		const int32 ChangeAtTick = MidiData->SongMaps.MusicTimestampBarToTick(ChangeAtBar);
		MidiData->Tracks[0].AddEvent(FMidiEvent(ChangeAtTick, FMidiMsg(SecondNumerator, SecondDenominator)));
		MidiData->Tracks[0].Sort();
		MidiData->ConformToLength(std::numeric_limits<int32>::max());

		return MidiData;
	}

	FString ToString(const FMusicTimeRange& Range)
	{
		if (Range.IsEmpty())
		{
			return TEXT("empty");
		}
		const FMusicTimestamp Start = Range.GetStart();
		const FMusicTimestamp End = Range.GetEnd();
		return FString::Printf(TEXT("%d:%.3f..%d:%.3f"), Start.Bar, Start.Beat, End.Bar, End.Beat);
	}

	/** FMusicTimeRange has no operator==, so compare the bounds it does expose. */
	bool HasSameBounds(const FMusicTimeRange& A, const FMusicTimeRange& B)
	{
		return A.GetStart() == B.GetStart() && A.GetEnd() == B.GetEnd();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeFromBarsTest,
		"Harmonix.Midi.MusicTimeRange.FromBars",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeFromBarsTest,
		"Harmonix.Midi.MusicTimeRange.FromBars",
		"[MustPass]")
	bool FMusicTimeRangeFromBarsTest::RunTest(const FString&)
	{
		// Widening whole bars needs no maps: bar N is bar N beat 1, whatever the tempo or meter.
		const FMusicTimeRange FiveThroughEight = FMusicTimeRange::FromBars(5, 4);
		TestFalse(TEXT("A four bar range is not empty"), FiveThroughEight.IsEmpty());
		TestEqual(TEXT("It starts at bar 5"), FiveThroughEight.GetStart().Bar, 5);
		TestEqual(TEXT("...on beat 1"), FiveThroughEight.GetStart().Beat, 1.f);
		TestEqual(TEXT("The upper bound is exclusive, so four bars from 5 ends at 9"), FiveThroughEight.GetEnd().Bar, 9);
		TestTrue(TEXT("A whole bar range is bar aligned"), FiveThroughEight.IsBarAligned());

		TestTrue(TEXT("Zero bars is empty"), FMusicTimeRange::FromBars(5, 0).IsEmpty());
		TestTrue(TEXT("A negative count is empty"), FMusicTimeRange::FromBars(5, -2).IsEmpty());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeToTimeRangeTest,
		"Harmonix.Midi.MusicTimeRange.ToTimeRange.OneBased",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeToTimeRangeTest,
		"Harmonix.Midi.MusicTimeRange.ToTimeRange.OneBased",
		"[MustPass]")
	bool FMusicTimeRangeToTimeRangeTest::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMaps(4, 4);
		FSongMaps& Maps = MidiData->SongMaps;
		const double SecondsPerBar = 4 * SecondsPerQuarterNote;

		FTimeRange TimeRange = FMusicTimeRange::FromBars(5, 4).ToTimeRange(Maps);

		// Bars are 1-based: bar 5 is FOUR bars after bar 1, not five. A 0-based conversion
		// (BarIndexToTick) would put both of these one bar late. That was UE-384889.
		TestNearlyEqual(TEXT("Bar 5 is four bars after bar 1"), TimeRange.GetStart(), 4.0 * SecondsPerBar, Tolerance);
		TestNearlyEqual(TEXT("Bars 5-9 end eight bars after bar 1"), TimeRange.GetEnd(), 8.0 * SecondsPerBar, Tolerance);
		TestNearlyEqual(TEXT("...spanning four bars"), TimeRange.GetLength(), 4.0 * SecondsPerBar, Tolerance);

		TimeRange = FMusicTimeRange::FromBars(1, 1).ToTimeRange(Maps);

		TestNearlyEqual(TEXT("Bar 1 is time 0"), TimeRange.GetStart(), 0.0, Tolerance);
		TestNearlyEqual(TEXT("One bar from bar 1 ends one bar in"), TimeRange.GetEnd(), SecondsPerBar, Tolerance);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeThreeFourTest,
		"Harmonix.Midi.MusicTimeRange.ToTimeRange.ThreeFour",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeThreeFourTest,
		"Harmonix.Midi.MusicTimeRange.ToTimeRange.ThreeFour",
		"[MustPass]")
	bool FMusicTimeRangeThreeFourTest::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMaps(3, 4);
		FSongMaps& Maps = MidiData->SongMaps;
		const double SecondsPerBar = 3 * SecondsPerQuarterNote;

		const FTimeRange TimeRange = FMusicTimeRange::FromBars(5, 4).ToTimeRange(Maps);

		// The same bar range is a shorter stretch of time in 3/4 than in 4/4. This is the
		// whole point of anchoring to musical time: the region re-derives when the meter changes.
		TestNearlyEqual(TEXT("Bar 5 in 3/4 is four three-beat bars in"), TimeRange.GetStart(), 4.0 * SecondsPerBar, Tolerance);
		TestNearlyEqual(TEXT("Bars 5-9 in 3/4 span four three-beat bars"), TimeRange.GetLength(), 4.0 * SecondsPerBar, Tolerance);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeFromTimeRangeTest,
		"Harmonix.Midi.MusicTimeRange.FromTimeRange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeFromTimeRangeTest,
		"Harmonix.Midi.MusicTimeRange.FromTimeRange",
		"[MustPass]")
	bool FMusicTimeRangeFromTimeRangeTest::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMaps(4, 4);
		FSongMaps& Maps = MidiData->SongMaps;
		const double SecondsPerBar = 4 * SecondsPerQuarterNote;

		const FMusicTimeRange Range = FMusicTimeRange::FromTimeRange(Maps, FTimeRange(4.0 * SecondsPerBar, 4.0 * SecondsPerBar));
		TestEqual(TEXT("A time four bars in is bar 5"), Range.GetStart().Bar, 5);
		TestNearlyEqual(TEXT("It lands on the bar line"), Range.GetStart().Beat, 1.f, 0.001f);
		TestEqual(TEXT("A four bar span ends at bar 9"), Range.GetEnd().Bar, 9);
		TestTrue(TEXT("A whole-bar span IS bar aligned"), Range.IsBarAligned());

		const FMusicTimeRange FromZero = FMusicTimeRange::FromTimeRange(Maps, FTimeRange(0.0, 2.0 * SecondsPerBar));
		TestEqual(TEXT("Time 0 is bar 1"), FromZero.GetStart().Bar, 1);
		TestEqual(TEXT("A two bar span ends at bar 3"), FromZero.GetEnd().Bar, 3);

		const FMusicTimeRange ZeroLength = FMusicTimeRange::FromTimeRange(Maps, FTimeRange(4.0 * SecondsPerBar, 0.0));
		TestTrue(TEXT("A zero length span is an empty range"), ZeroLength.IsEmpty());

		// Why this type reports loop regions: a span that does not land on bar lines is reported
		// where it actually is, not rounded down to whole bars.
		const FMusicTimeRange Ragged = FMusicTimeRange::FromTimeRange(Maps, FTimeRange(0.5 * SecondsPerBar, 4.0 * SecondsPerBar));
		TestFalse(TEXT("A mid-bar span is not bar aligned"), Ragged.IsBarAligned());
		TestEqual(TEXT("A mid-bar span starts in bar 1"), Ragged.GetStart().Bar, 1);
		TestNearlyEqual(TEXT("...on beat 3 of it"), Ragged.GetStart().Beat, 3.f, 0.001f);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeRoundTripTest,
		"Harmonix.Midi.MusicTimeRange.RoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeRoundTripTest,
		"Harmonix.Midi.MusicTimeRange.RoundTrip",
		"[MustPass]")
	bool FMusicTimeRangeRoundTripTest::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMaps(4, 4);
		FSongMaps& Maps = MidiData->SongMaps;

		const FMusicTimeRange Cases[] =
		{
			FMusicTimeRange::FromBars(1, 1),
			FMusicTimeRange::FromBars(1, 8),
			FMusicTimeRange::FromBars(5, 4),
			FMusicTimeRange::FromBars(17, 32),
		};

		for (const FMusicTimeRange& Original : Cases)
		{
			const FMusicTimeRange RoundTripped = FMusicTimeRange::FromTimeRange(Maps, Original.ToTimeRange(Maps));

			TestTrue(
				FString::Printf(TEXT("%s survives the trip bar aligned, got %s"), *ToString(Original), *ToString(RoundTripped)),
				RoundTripped.IsBarAligned());
			TestTrue(
				FString::Printf(TEXT("%s round trips through seconds, got %s"), *ToString(Original), *ToString(RoundTripped)),
				HasSameBounds(RoundTripped, Original));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeCountInTest,
		"Harmonix.Midi.MusicTimeRange.CountInBars",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeCountInTest,
		"Harmonix.Midi.MusicTimeRange.CountInBars",
		"[MustPass]")
	bool FMusicTimeRangeCountInTest::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMaps(4, 4);
		FSongMaps& Maps = MidiData->SongMaps;
		const double SecondsPerBar = 4 * SecondsPerQuarterNote;

		// Bar 0 is legitimate: bars at or below 0 are count-in, one bar BEFORE bar 1. Count-in
		// lands before time 0, so the seconds these produce are negative.
		FTimeRange TimeRange = FMusicTimeRange::FromBars(0, 2).ToTimeRange(Maps);
		TestNearlyEqual(TEXT("Bar 0 is one bar before bar 1"), TimeRange.GetStart(), -1.0 * SecondsPerBar, Tolerance);
		TestNearlyEqual(TEXT("Bars 0-2 end at bar 2"), TimeRange.GetEnd(), 1.0 * SecondsPerBar, Tolerance);

		TimeRange = FMusicTimeRange::FromBars(-1, 1).ToTimeRange(Maps);
		TestNearlyEqual(TEXT("Bar -1 is two bars before bar 1"), TimeRange.GetStart(), -2.0 * SecondsPerBar, Tolerance);

		const FMusicTimeRange RoundTripped =
			FMusicTimeRange::FromTimeRange(Maps, FMusicTimeRange::FromBars(0, 2).ToTimeRange(Maps));
		TestTrue(
			FString::Printf(TEXT("A count-in range round trips, got %s"), *ToString(RoundTripped)),
			HasSameBounds(RoundTripped, FMusicTimeRange::FromBars(0, 2)));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeSpanConstructorTest,
		"Harmonix.Midi.MusicTimeRange.SpanConstructor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeSpanConstructorTest,
		"Harmonix.Midi.MusicTimeRange.SpanConstructor",
		"[MustPass]")
	bool FMusicTimeRangeSpanConstructorTest::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMaps(4, 4);
		FSongMaps& Maps = MidiData->SongMaps;
		const FMusicTimestamp BarThree(3, 1.0f);

		const FMusicTimeRange FourBars(Maps, BarThree, 4, EMusicTimeSpanLengthUnits::Bars);
		TestEqual(TEXT("Four bars from bar 3 ends at bar 7"), FourBars.GetEnd().Bar, 7);
		TestNearlyEqual(TEXT("...on the bar line"), FourBars.GetEnd().Beat, 1.f, 0.001f);

		// Six beats is a bar and a half in 4/4, so the end lands mid-bar.
		const FMusicTimeRange SixBeats(Maps, BarThree, 6, EMusicTimeSpanLengthUnits::Beats);
		TestEqual(TEXT("Six beats from bar 3 lands in bar 4"), SixBeats.GetEnd().Bar, 4);
		TestNearlyEqual(TEXT("...on beat 3"), SixBeats.GetEnd().Beat, 3.f, 0.001f);
		TestFalse(TEXT("A mid-bar end is not bar aligned"), SixBeats.IsBarAligned());

		// Every unit other than Bars and Beats is a fixed note value.
		const FMusicTimeRange SixQuarters(Maps, FMusicTimestamp(1, 1.0f), 6, EMusicTimeSpanLengthUnits::QuarterNotes);
		TestEqual(TEXT("Six quarter notes from bar 1 lands in bar 2"), SixQuarters.GetEnd().Bar, 2);
		TestNearlyEqual(TEXT("...on beat 3"), SixQuarters.GetEnd().Beat, 3.f, 0.001f);

		const FMusicTimeRange FourEighths(Maps, FMusicTimestamp(1, 1.0f), 4, EMusicTimeSpanLengthUnits::EighthNotes);
		TestEqual(TEXT("Four eighth notes is two quarters, so still bar 1"), FourEighths.GetEnd().Bar, 1);
		TestNearlyEqual(TEXT("...on beat 3"), FourEighths.GetEnd().Beat, 3.f, 0.001f);

		// A non-positive length collapses to Start, which is what IsEmpty() reports.
		const FMusicTimeRange ZeroLength(Maps, FMusicTimestamp(5, 1.0f), 0, EMusicTimeSpanLengthUnits::Bars);
		TestTrue(TEXT("A zero length span is empty"), ZeroLength.IsEmpty());
		const FMusicTimeRange NegativeLength(Maps, FMusicTimestamp(5, 1.0f), -3, EMusicTimeSpanLengthUnits::Bars);
		TestTrue(TEXT("A negative length span is empty"), NegativeLength.IsEmpty());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeSpanAcrossMeterChangeTest,
		"Harmonix.Midi.MusicTimeRange.SpanAcrossMeterChange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeSpanAcrossMeterChangeTest,
		"Harmonix.Midi.MusicTimeRange.SpanAcrossMeterChange",
		"[MustPass]")
	bool FMusicTimeRangeSpanAcrossMeterChangeTest::RunTest(const FString&)
	{
		// 4/4 until bar 5, then 6/8. The denominator changes too, so a beat stops being a quarter
		// note at bar 5 - a conversion that reuses the meter at the start gets both cases wrong.
		const TSharedPtr<FMidiFileData> MidiData = BuildMapsWithMeterChange(4, 4, 5, 6, 8);
		FSongMaps& Maps = MidiData->SongMaps;
		const FMusicTimestamp BarThree(3, 1.0f);

		const double SecondsPerFourFourBar = 4 * SecondsPerQuarterNote;
		const double SecondsPerSixEightBar = 6 * (SecondsPerQuarterNote / 2);
		const double BarThreeSeconds = 2.0 * SecondsPerFourFourBar;

		// Bars 3 and 4 are 4/4, bars 5 and 6 are 6/8. The end bar is meter independent, but the
		// stretch of time it covers is not: assuming 4/4 throughout would overrun by a full second.
		const FMusicTimeRange FourBars(Maps, BarThree, 4, EMusicTimeSpanLengthUnits::Bars);
		TestEqual(TEXT("Four bars from bar 3 still ends at bar 7"), FourBars.GetEnd().Bar, 7);

		const FTimeRange FourBarsTime = FourBars.ToTimeRange(Maps);
		TestNearlyEqual(TEXT("It starts two 4/4 bars in"), FourBarsTime.GetStart(), BarThreeSeconds, Tolerance);
		TestNearlyEqual(
			TEXT("It spans two 4/4 bars then two 6/8 bars"),
			FourBarsTime.GetLength(),
			2.0 * SecondsPerFourFourBar + 2.0 * SecondsPerSixEightBar,
			Tolerance);

		// Eight beats covers bars 3 and 4, landing on bar 5. The remaining two are eighth notes,
		// so they reach beat 3 of a 6/8 bar rather than beat 5.
		const FMusicTimeRange TenBeats(Maps, BarThree, 10, EMusicTimeSpanLengthUnits::Beats);
		TestEqual(TEXT("Ten beats from bar 3 lands in bar 5"), TenBeats.GetEnd().Bar, 5);
		TestNearlyEqual(TEXT("...on beat 3, because beats are eighth notes there"), TenBeats.GetEnd().Beat, 3.f, 0.001f);

		const FTimeRange TenBeatsTime = TenBeats.ToTimeRange(Maps);
		TestNearlyEqual(
			TEXT("Two of the ten beats are eighth notes, so the span is shorter than ten quarters"),
			TenBeatsTime.GetLength(),
			8.0 * SecondsPerQuarterNote + 2.0 * (SecondsPerQuarterNote / 2),
			Tolerance);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeLengthBeatsTest,
		"Harmonix.Midi.MusicTimeRange.GetLengthBeats",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeLengthBeatsTest,
		"Harmonix.Midi.MusicTimeRange.GetLengthBeats",
		"[MustPass]")
	bool FMusicTimeRangeLengthBeatsTest::RunTest(const FString&)
	{
		{
			const TSharedPtr<FMidiFileData> MidiData = BuildMaps(4, 4);
			FSongMaps& Maps = MidiData->SongMaps;

			TestNearlyEqual(TEXT("Four 4/4 bars is sixteen beats"), FMusicTimeRange::FromBars(5, 4).GetLengthBeats(Maps), 16.f, 0.001f);
			TestNearlyEqual(TEXT("An empty range is zero beats"), FMusicTimeRange::FromBars(5, 0).GetLengthBeats(Maps), 0.f, 0.001f);

			const FMusicTimeRange HalfBar(Maps, FMusicTimestamp(1, 1.0f), 2, EMusicTimeSpanLengthUnits::Beats);
			TestNearlyEqual(TEXT("A two beat span is two beats long"), HalfBar.GetLengthBeats(Maps), 2.f, 0.001f);
		}

		{
			// Bars 1 and 2 are 4/4 (four beats each), bars 3 and 4 are 6/8 (six beats each).
			const TSharedPtr<FMidiFileData> MidiData = BuildMapsWithMeterChange(4, 4, 3, 6, 8);
			FSongMaps& Maps = MidiData->SongMaps;

			TestNearlyEqual(
				TEXT("Two 4/4 bars then two 6/8 bars is twenty beats"),
				FMusicTimeRange::FromBars(1, 4).GetLengthBeats(Maps),
				20.f,
				0.001f);
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicTimeRangeEmptyConversionTest,
		"Harmonix.Midi.MusicTimeRange.EmptyRangeToTimeRange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMusicTimeRangeEmptyConversionTest,
		"Harmonix.Midi.MusicTimeRange.EmptyRangeToTimeRange",
		"[MustPass]")
	bool FMusicTimeRangeEmptyConversionTest::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMaps(4, 4);
		FSongMaps& Maps = MidiData->SongMaps;
		const double SecondsPerBar = 4 * SecondsPerQuarterNote;

		// An empty range resolves to a zero length span, so a caller that pushes it down
		// without checking IsEmpty() still ends up with "no loop" rather than a stray region.
		const FMusicTimeRange Empty = FMusicTimeRange::FromBars(5, 0);
		TestTrue(TEXT("Zero bars widens to an empty range"), Empty.IsEmpty());
		TestTrue(TEXT("An empty range is bar aligned"), Empty.IsBarAligned());

		const FTimeRange EmptyTime = Empty.ToTimeRange(Maps);
		TestNearlyEqual(TEXT("FromBars discards the bar when empty, so it starts at 0"), EmptyTime.GetStart(), 0.0, Tolerance);
		TestNearlyEqual(TEXT("An empty range has no length"), EmptyTime.GetLength(), 0.0, Tolerance);

		// An empty range built at a bar keeps that bar. Only the length is guaranteed to be zero.
		const FMusicTimeRange EmptyAtBarFive(Maps, FMusicTimestamp(5, 1.0f), 0, EMusicTimeSpanLengthUnits::Bars);
		const FTimeRange EmptyAtBarFiveTime = EmptyAtBarFive.ToTimeRange(Maps);
		TestTrue(TEXT("A zero length span at bar 5 is empty"), EmptyAtBarFive.IsEmpty());
		TestNearlyEqual(TEXT("...and still reports bar 5 as its start"), EmptyAtBarFiveTime.GetStart(), 4.0 * SecondsPerBar, Tolerance);
		TestNearlyEqual(TEXT("...with no length"), EmptyAtBarFiveTime.GetLength(), 0.0, Tolerance);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTimeRangeWrapTimeToRangeTest,
		"Harmonix.Midi.MusicTimeRange.WrapTimeToRange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTimeRangeWrapTimeToRangeTest,
		"Harmonix.Midi.MusicTimeRange.WrapTimeToRange",
		"[MustPass]")
	bool FTimeRangeWrapTimeToRangeTest::RunTest(const FString&)
	{
		// Seconds, not musical time: a loop that starts two seconds in and runs for four.
		const FTimeRange Range(2.0, 4.0);

		TestNearlyEqual(TEXT("A time already in the range is left alone"), Range.WrapTimeToRange(3.5), 3.5, Tolerance);
		TestNearlyEqual(TEXT("The start wraps to itself"), Range.WrapTimeToRange(2.0), 2.0, Tolerance);

		// The end is exclusive, so it is the first time that wraps rather than the last that does not.
		TestNearlyEqual(TEXT("The end wraps back to the start"), Range.WrapTimeToRange(6.0), 2.0, Tolerance);
		TestNearlyEqual(TEXT("A time past the end keeps its offset into the loop"), Range.WrapTimeToRange(7.5), 3.5, Tolerance);
		TestNearlyEqual(TEXT("Several loops past the end wraps just as far"), Range.WrapTimeToRange(19.5), 3.5, Tolerance);

		// A time BELOW the start is where Fmod's sign convention used to leak out: it returned the
		// negative offset unchanged, so the "wrapped" time landed before the range, not inside it.
		TestNearlyEqual(TEXT("A time below the start wraps to the end of the loop"), Range.WrapTimeToRange(1.0), 5.0, Tolerance);
		TestNearlyEqual(TEXT("Exactly one loop below the start is the start"), Range.WrapTimeToRange(-2.0), 2.0, Tolerance);
		TestNearlyEqual(TEXT("Several loops below the start wraps just as far"), Range.WrapTimeToRange(-9.5), 2.5, Tolerance);
		TestNearlyEqual(TEXT("A time below zero in a loop that starts at zero still wraps"), FTimeRange(0.0, 4.0).WrapTimeToRange(-1.0), 3.0, Tolerance);

		// Whatever went in, what comes out has to be somewhere the range's own bounds check accepts.
		const double Times[] = { 3.5, 2.0, 6.0, 7.5, 19.5, 1.0, -2.0, -9.5, -1.0e6, 1.0e6 };
		for (double Time : Times)
		{
			TestTrue(
				*FString::Printf(TEXT("Wrapping %f lands in the range"), Time),
				Range.IsTimeInRange(Range.WrapTimeToRange(Time)));
		}

		// An empty range has nowhere to wrap to. It reports its start rather than dividing by zero.
		const FTimeRange Empty(2.0, 0.0);
		TestNearlyEqual(TEXT("An empty range wraps everything to its start"), Empty.WrapTimeToRange(9.0), 2.0, Tolerance);
		TestNearlyEqual(TEXT("...from below as well"), Empty.WrapTimeToRange(-9.0), 2.0, Tolerance);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTimeRangeIsTimeInRangeTest,
		"Harmonix.Midi.MusicTimeRange.IsTimeInRange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTimeRangeIsTimeInRangeTest,
		"Harmonix.Midi.MusicTimeRange.IsTimeInRange",
		"[MustPass]")
	bool FTimeRangeIsTimeInRangeTest::RunTest(const FString&)
	{
		const FTimeRange Range(2.0, 4.0);

		// Half open, and that is what makes looping work: the end of one pass is the start of the
		// next, so exactly one of them can own the boundary. WrapTimeToRange is tested against
		// this, which is the reason it is pinned here rather than left to the implementation.
		TestTrue(TEXT("The start is in the range"), Range.IsTimeInRange(2.0));
		TestTrue(TEXT("The middle is in the range"), Range.IsTimeInRange(4.0));
		TestTrue(TEXT("A time just short of the end is in the range"), Range.IsTimeInRange(5.999));
		TestFalse(TEXT("The end is NOT in the range"), Range.IsTimeInRange(6.0));
		TestFalse(TEXT("A time just short of the start is not in the range"), Range.IsTimeInRange(1.999));
		TestFalse(TEXT("A time past the end is not in the range"), Range.IsTimeInRange(7.5));

		// Count-in bars sit before bar 1, so they convert to negative seconds. A range over them
		// is ordinary, not a degenerate case.
		const FTimeRange OverCountIn(-2.0, 4.0);
		TestTrue(TEXT("A negative start is in its own range"), OverCountIn.IsTimeInRange(-2.0));
		TestTrue(TEXT("Time 0 is inside a range that spans it"), OverCountIn.IsTimeInRange(0.0));
		TestFalse(TEXT("...and its end is still exclusive"), OverCountIn.IsTimeInRange(2.0));

		// Nothing is inside an empty range, including its own start. WrapTimeToRange still returns
		// that start, so the two disagree by design: wrapping always has to yield some time.
		const FTimeRange Empty(2.0, 0.0);
		TestFalse(TEXT("An empty range contains nothing"), Empty.IsTimeInRange(2.0));
		TestFalse(TEXT("...not even the time it wraps to"), Empty.IsTimeInRange(Empty.WrapTimeToRange(2.0)));

		return true;
	}
}

#endif
