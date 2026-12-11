// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "HarmonixMidi/BarMap.h"
#include "HarmonixMidi/SongMaps.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace HarmonixMidiTests::BarMapTests
{
	/**
	 * A bar map holding one time signature at bar index 0, so bar 1 is tick 0 and every
	 * count-in tick is negative. This is the path that reads time signature points.
	 */
	FBarMap MakeMap(int32 Numerator, int32 Denominator)
	{
		FBarMap Map;
		Map.AddTimeSignatureAtBarIncludingCountIn(0, Numerator, Denominator);
		return Map;
	}

	void CheckTimestamp(FAutomationTestBase& Test, const FBarMap& Map, float Tick, int32 ExpectedBar, float ExpectedBeat, const TCHAR* MapDescription)
	{
		const FMusicTimestamp Timestamp = Map.TickToMusicTimestamp(Tick);
		Test.TestEqual(
			FString::Printf(TEXT("%s: tick %.1f is in bar %d, got bar %d"), MapDescription, Tick, ExpectedBar, Timestamp.Bar),
			Timestamp.Bar,
			ExpectedBar);
		Test.TestEqual(
			FString::Printf(TEXT("%s: tick %.1f is on beat %.4f, got beat %.4f"), MapDescription, Tick, ExpectedBeat, Timestamp.Beat),
			Timestamp.Beat,
			ExpectedBeat,
			0.001f);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBarMapCountInBarLineTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.CountInBarLines.FourFour",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FBarMapCountInBarLineTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.CountInBarLines.FourFour",
		"[MustPass]")
	bool FBarMapCountInBarLineTest::RunTest(const FString&)
	{
		const FBarMap Map = MakeMap(4, 4);
		const int32 BarTicks = 4 * Map.GetTicksPerQuarterNote();

		// A tick exactly on a count-in bar line belongs to the bar it starts, not to the end of
		// the previous one. Beat is 1-based within a bar, so in 4/4 a beat of 5 is out of meter.
		CheckTimestamp(*this, Map, 0.f, 1, 1.f, TEXT("4/4"));
		CheckTimestamp(*this, Map, -1.f * BarTicks, 0, 1.f, TEXT("4/4"));
		CheckTimestamp(*this, Map, -2.f * BarTicks, -1, 1.f, TEXT("4/4"));
		CheckTimestamp(*this, Map, -4.f * BarTicks, -3, 1.f, TEXT("4/4"));

		// Mid-bar count-in ticks were always spelled correctly and must not regress.
		CheckTimestamp(*this, Map, -0.5f * BarTicks, 0, 3.f, TEXT("4/4"));
		CheckTimestamp(*this, Map, -1.5f * BarTicks, -1, 3.f, TEXT("4/4"));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBarMapCountInThreeFourTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.CountInBarLines.ThreeFour",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FBarMapCountInThreeFourTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.CountInBarLines.ThreeFour",
		"[MustPass]")
	bool FBarMapCountInThreeFourTest::RunTest(const FString&)
	{
		const FBarMap Map = MakeMap(3, 4);
		const int32 BarTicks = 3 * Map.GetTicksPerQuarterNote();

		// The bar length comes from the time signature, so the boundary arithmetic has to hold
		// for a bar that is not four beats long.
		CheckTimestamp(*this, Map, 0.f, 1, 1.f, TEXT("3/4"));
		CheckTimestamp(*this, Map, -1.f * BarTicks, 0, 1.f, TEXT("3/4"));
		CheckTimestamp(*this, Map, -2.f * BarTicks, -1, 1.f, TEXT("3/4"));

		CheckTimestamp(*this, Map, -0.5f * BarTicks, 0, 2.5f, TEXT("3/4"));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBarMapEmptyMapAgreesTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.EmptyMapAgrees",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FBarMapEmptyMapAgreesTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.EmptyMapAgrees",
		"[MustPass]")
	bool FBarMapEmptyMapAgreesTest::RunTest(const FString&)
	{
		// A map with no time signature points assumes 4/4 and takes a separate branch. It has
		// always spelled count-in bar lines correctly, so pinning both branches to the same
		// answers is what stops them drifting apart again.
		const FBarMap EmptyMap;
		const FBarMap FourFourMap = MakeMap(4, 4);
		const int32 BarTicks = 4 * EmptyMap.GetTicksPerQuarterNote();

		const float Ticks[] =
		{
			0.f,
			-1.f * BarTicks,
			-2.f * BarTicks,
			-4.f * BarTicks,
			-0.5f * BarTicks,
			-1.5f * BarTicks,
		};

		for (const float Tick : Ticks)
		{
			const FMusicTimestamp FromEmpty = EmptyMap.TickToMusicTimestamp(Tick);
			const FMusicTimestamp FromPoints = FourFourMap.TickToMusicTimestamp(Tick);

			TestTrue(
				FString::Printf(
					TEXT("Tick %.1f resolves the same with and without time signature points: bar %d beat %.4f vs bar %d beat %.4f"),
					Tick, FromEmpty.Bar, FromEmpty.Beat, FromPoints.Bar, FromPoints.Beat),
				FromEmpty.Bar == FromPoints.Bar && FMath::IsNearlyEqual(FromEmpty.Beat, FromPoints.Beat, 0.001f));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBarMapFractionalCountInTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.FractionalCountIn",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FBarMapFractionalCountInTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.FractionalCountIn",
		"[MustPass]")
	bool FBarMapFractionalCountInTest::RunTest(const FString&)
	{
		const FBarMap Map = MakeMap(4, 4);
		const int32 BarTicks = 4 * Map.GetTicksPerQuarterNote();
		const int32 BeatTicks = Map.GetTicksPerQuarterNote();

		// A tick a fraction short of a bar line is still in the bar before it, so the fix for
		// exact bar lines must not round a sub-tick negative remainder up past the line.
		const float BeatsShort = 0.5f / BeatTicks;
		CheckTimestamp(*this, Map, -0.5f, 0, 5.f - BeatsShort, TEXT("4/4 fractional"));
		CheckTimestamp(*this, Map, -1.f * BarTicks - 0.5f, -1, 5.f - BeatsShort, TEXT("4/4 fractional"));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBarMapZeroTimeSignatureTest,
		"Harmonix.Midi.BarMap.ZeroInTimeSignatureFilledIn",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FBarMapZeroTimeSignatureTest,
		"Harmonix.Midi.BarMap.ZeroInTimeSignatureFilledIn",
		"[MustPass]")
	bool FBarMapZeroTimeSignatureTest::RunTest(const FString&)
	{
		const FTimeSignature ZeroSignatures[] = { FTimeSignature{0, 4}, FTimeSignature{4, 0}, FTimeSignature{0, 0}, FTimeSignature{0, 8}, FTimeSignature{3, 0} };

		for (const FTimeSignature& Zero : ZeroSignatures)
		{
			const FTimeSignature Filled = Zero.WithZerosFilled();
			// At the song start, and after a 3/4 bar so the zero point does not start at tick 0.
			for (const bool bAfterThreeFour : { false, true })
			{
				FBarMap ZeroMap;
				FBarMap FilledMap;
				int32 ChangeBar = 0;
				if (bAfterThreeFour)
				{
					ZeroMap.AddTimeSignatureAtBarIncludingCountIn(0, 3, 4);
					FilledMap.AddTimeSignatureAtBarIncludingCountIn(0, 3, 4);
					ChangeBar = 1;
				}
				ZeroMap.AddTimeSignatureAtBarIncludingCountIn(ChangeBar, Zero.Numerator, Zero.Denominator);
				FilledMap.AddTimeSignatureAtBarIncludingCountIn(ChangeBar, Filled.Numerator, Filled.Denominator);

				const FString Description = FString::Printf(TEXT("%d/%d%s"), Zero.Numerator, Zero.Denominator, bAfterThreeFour ? TEXT(" after 3/4") : TEXT(""));
				TestTrue(FString::Printf(TEXT("%s: stored filled in"), *Description), ZeroMap.GetTimeSignatureAtBar(ChangeBar + ZeroMap.GetStartBar()) == Filled);
				FBarMap SetMap = FilledMap;
				SetMap.SetLastTimeSignature(Zero);
				TestTrue(FString::Printf(TEXT("%s: set filled in"), *Description), SetMap.GetTimeSignaturePoint(SetMap.GetNumTimeSignaturePoints() - 1).TimeSignature == Filled);
				const int32 BeatTicks = FilledMap.GetTicksPerQuarterNote();

				for (const int32 Tick : { -5 * BeatTicks, 0, BeatTicks / 2, 3 * BeatTicks, 7 * BeatTicks + 5, 21 * BeatTicks })
				{
					int32 ZeroBeatsPerBar = 0;
					int32 FilledBeatsPerBar = 0;
					const FMusicTimestamp ZeroTimestamp = ZeroMap.TickToMusicTimestamp(Tick, &ZeroBeatsPerBar);
					const FMusicTimestamp FilledTimestamp = FilledMap.TickToMusicTimestamp(Tick, &FilledBeatsPerBar);
					TestTrue(
						FString::Printf(TEXT("%s: tick %d is bar %d beat %.4f, as filled in, got bar %d beat %.4f"), *Description, Tick,
							FilledTimestamp.Bar, FilledTimestamp.Beat, ZeroTimestamp.Bar, ZeroTimestamp.Beat),
						ZeroTimestamp.Bar == FilledTimestamp.Bar && FMath::IsNearlyEqual(ZeroTimestamp.Beat, FilledTimestamp.Beat, 0.001f));
					TestEqual(FString::Printf(TEXT("%s: tick %d beats per bar"), *Description, Tick), ZeroBeatsPerBar, FilledBeatsPerBar);
					TestEqual(FString::Printf(TEXT("%s: tick %d round trips through a timestamp"), *Description, Tick),
						ZeroMap.MusicTimestampToTick(ZeroTimestamp), float(Tick), 0.01f);

					int32 BarIndex = 0;
					int32 BeatInBar = 0;
					int32 TickInBeat = 0;
					int32 BeatsPerBar = 0;
					ZeroMap.TickToBarBeatTickIncludingCountIn(Tick, BarIndex, BeatInBar, TickInBeat, &BeatsPerBar);
					int32 FilledBarIndex = 0;
					int32 FilledBeatInBar = 0;
					int32 FilledTickInBeat = 0;
					FilledMap.TickToBarBeatTickIncludingCountIn(Tick, FilledBarIndex, FilledBeatInBar, FilledTickInBeat);
					TestTrue(
						FString::Printf(TEXT("%s: tick %d is bar index %d beat %d tick %d, as filled in, got %d %d %d"), *Description, Tick,
							FilledBarIndex, FilledBeatInBar, FilledTickInBeat, BarIndex, BeatInBar, TickInBeat),
						BarIndex == FilledBarIndex && BeatInBar == FilledBeatInBar && TickInBeat == FilledTickInBeat);
					TestEqual(FString::Printf(TEXT("%s: tick %d bar/beat/tick beats per bar"), *Description, Tick), BeatsPerBar, FilledBeatsPerBar);
					TestEqual(FString::Printf(TEXT("%s: tick %d round trips through bar/beat/tick"), *Description, Tick),
						ZeroMap.BarBeatTickIncludingCountInToTick(BarIndex, BeatInBar, TickInBeat), Tick);

					const float FractionalBar = ZeroMap.TickToFractionalBarIncludingCountIn(float(Tick));
					const float FractionalBeat = ZeroMap.TickToFractionalBeatIncludingCountIn(float(Tick));
					TestEqual(FString::Printf(TEXT("%s: tick %d fractional bar"), *Description, Tick),
						FractionalBar, FilledMap.TickToFractionalBarIncludingCountIn(float(Tick)), 0.001f);
					TestEqual(FString::Printf(TEXT("%s: tick %d fractional beat"), *Description, Tick),
						FractionalBeat, FilledMap.TickToFractionalBeatIncludingCountIn(float(Tick)), 0.001f);
					TestEqual(FString::Printf(TEXT("%s: fractional bar %.4f to tick"), *Description, FractionalBar),
						ZeroMap.FractionalBarIncludingCountInToTick(FractionalBar), FilledMap.FractionalBarIncludingCountInToTick(FractionalBar), 0.01f);
					TestEqual(FString::Printf(TEXT("%s: fractional beat %.4f to tick"), *Description, FractionalBeat),
						ZeroMap.FractionalBeatIncludingCountInToTick(FractionalBeat), FilledMap.FractionalBeatIncludingCountInToTick(FractionalBeat), 0.01f);
				}

				const int32 BarAfterChange = ChangeBar + 2;
				int32 ZeroBeatsPerBar = 0;
				int32 FilledBeatsPerBar = 0;
				TestEqual(FString::Printf(TEXT("%s: bar index %d starts where it does filled in"), *Description, BarAfterChange),
					ZeroMap.BarIncludingCountInToTick(BarAfterChange, &ZeroBeatsPerBar), FilledMap.BarIncludingCountInToTick(BarAfterChange, &FilledBeatsPerBar));
				TestEqual(FString::Printf(TEXT("%s: bar index %d beats per bar"), *Description, BarAfterChange), ZeroBeatsPerBar, FilledBeatsPerBar);

				// A signature after the zero one lands where it would after filled-in bars.
				ZeroMap.AddTimeSignatureAtBarIncludingCountIn(BarAfterChange, 6, 8);
				FilledMap.AddTimeSignatureAtBarIncludingCountIn(BarAfterChange, 6, 8);
				const FTimeSignaturePoint& ZeroNext = ZeroMap.GetTimeSignaturePoint(ZeroMap.GetNumTimeSignaturePoints() - 1);
				const FTimeSignaturePoint& FilledNext = FilledMap.GetTimeSignaturePoint(FilledMap.GetNumTimeSignaturePoints() - 1);
				TestEqual(FString::Printf(TEXT("%s: the next signature's tick"), *Description), ZeroNext.StartTick, FilledNext.StartTick);
				TestEqual(FString::Printf(TEXT("%s: the next signature's beat"), *Description), ZeroNext.BeatIndex, FilledNext.BeatIndex);
			}
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBarMapCopiedMapBeforeFirstPointTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.CopiedMapBeforeFirstPoint",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FBarMapCopiedMapBeforeFirstPointTest,
		"Harmonix.Midi.BarMap.TickToMusicTimestamp.CopiedMapBeforeFirstPoint",
		"[MustPass]")
	bool FBarMapCopiedMapBeforeFirstPointTest::RunTest(const FString&)
	{
		// A copy taken from mid-song starts with a point past bar index 0, and ticks before it count back from that point.
		FBarMap Song;
		Song.AddTimeSignatureAtBarIncludingCountIn(0, 4, 4);
		Song.AddTimeSignatureAtBarIncludingCountIn(5, 3, 4);
		const int32 ChangeTick = Song.BarIncludingCountInToTick(5);

		FBarMap Copy;
		Copy.Copy(Song, ChangeTick);
		TestEqual(TEXT("The copy starts at the 3/4 point"), Copy.GetTimeSignaturePoint(0).BarIndex, 5);

		for (const float Tick : { 1.f, 0.5f * ChangeTick, ChangeTick - 1.f })
		{
			const FMusicTimestamp Timestamp = Copy.TickToMusicTimestamp(Tick);
			TestEqual(FString::Printf(TEXT("Tick %.1f before the copy's first point round trips, through bar %d beat %.4f"), Tick, Timestamp.Bar, Timestamp.Beat),
				Copy.MusicTimestampToTick(Timestamp), Tick, 0.01f);
		}

		return true;
	}

	/** Builds a bar map the way one was saved before adding a point filled zeros in: zeros stored as given, and the points after one counted through them. */
	struct FLegacyBarMap : public FBarMap
	{
		void SetRawPoint(int32 Index, const FTimeSignature& TimeSignature, int32 StartTick, int32 BeatIndex)
		{
			Points[Index].TimeSignature = TimeSignature;
			Points[Index].StartTick = StartTick;
			Points[Index].BeatIndex = BeatIndex;
		}
	};

	FBarMap SaveAndLoad(const FBarMap& Map)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, true);
		FBarMap::StaticStruct()->SerializeItem(Writer, const_cast<FBarMap*>(&Map), nullptr);
		FBarMap Loaded;
		FMemoryReader Reader(Bytes, true);
		FBarMap::StaticStruct()->SerializeItem(Reader, &Loaded, nullptr);
		return Loaded;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBarMapLoadFillsZerosTest,
		"Harmonix.Midi.BarMap.PostSerialize.LoadFillsZeros",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FBarMapLoadFillsZerosTest,
		"Harmonix.Midi.BarMap.PostSerialize.LoadFillsZeros",
		"[MustPass]")
	bool FBarMapLoadFillsZerosTest::RunTest(const FString&)
	{
		// A saved map with a zero loads the same as one built now, with the zero filled in and the points after it placed again.
		struct FCase
		{
			FTimeSignature Zero;
			int32 SavedSecondTick;
			int32 SavedSecondBeat;
		};
		FBarMap Probe;
		const int32 TicksPerQuarterNote = Probe.GetTicksPerQuarterNote();
		const FCase Cases[] =
		{
			// A zero numerator made each bar 0 ticks and 0 beats, so bar 2 was saved at tick 0, beat 0.
			{ { 0, 4 }, 0, 0 },
			// A zero denominator measured a beat as a quarter note, so bar 2 was saved where 4/4 puts it.
			{ { 4, 0 }, 8 * TicksPerQuarterNote, 8 },
		};

		for (const FCase& Case : Cases)
		{
			const FString What = FString::Printf(TEXT("Saved %d/%d"), Case.Zero.Numerator, Case.Zero.Denominator);

			FLegacyBarMap Saved;
			Saved.AddTimeSignatureAtBarIncludingCountIn(0, 4, 4);
			Saved.AddTimeSignatureAtBarIncludingCountIn(2, 3, 4);
			Saved.SetRawPoint(0, Case.Zero, 0, 0);
			Saved.SetRawPoint(1, FTimeSignature(3, 4), Case.SavedSecondTick, Case.SavedSecondBeat);

			FBarMap Expected;
			Expected.AddTimeSignatureAtBarIncludingCountIn(0, Case.Zero.Numerator, Case.Zero.Denominator);
			Expected.AddTimeSignatureAtBarIncludingCountIn(2, 3, 4);

			const FBarMap Loaded = SaveAndLoad(Saved);
			UTEST_TRUE(*(What + TEXT(": loads the same as a map built now")), Loaded == Expected);
			UTEST_TRUE(*(What + TEXT(": first point filled in")), Loaded.GetTimeSignatureAtTick(0) == FTimeSignature(4, 4));
			UTEST_EQUAL(*(What + TEXT(": bar 3 starts after two 4/4 bars")), Loaded.MusicTimestampBarToTick(3), 8 * TicksPerQuarterNote);

			const FMusicTimestamp Timestamp = Loaded.TickToMusicTimestamp(float(9 * TicksPerQuarterNote));
			UTEST_EQUAL(*(What + TEXT(": a tick in the 3/4 section is in bar 3")), Timestamp.Bar, 3);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": on beat 2")), Timestamp.Beat, 2.0f, 0.001f);
		}

		// A map with no zeros loads unchanged.
		FBarMap Clean;
		Clean.AddTimeSignatureAtBarIncludingCountIn(0, 4, 4);
		Clean.AddTimeSignatureAtBarIncludingCountIn(2, 3, 4);
		UTEST_TRUE(TEXT("A map with no zeros loads unchanged"), SaveAndLoad(Clean) == Clean);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBarMapCountInSubdivisionsTest,
		"Harmonix.Midi.BarMap.SubdivisionToMidiTicks.CountInUsesFirstTimeSignature",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FBarMapCountInSubdivisionsTest,
		"Harmonix.Midi.BarMap.SubdivisionToMidiTicks.CountInUsesFirstTimeSignature",
		"[MustPass]")
	bool FBarMapCountInSubdivisionsTest::RunTest(const FString&)
	{
		// A count-in tick is sized in the first time signature, as the rest of the bar map counts it, not as 4/4.
		for (const FTimeSignature& Meter : { FTimeSignature{ 3, 4 }, FTimeSignature{ 6, 8 } })
		{
			const FBarMap Map = MakeMap(Meter.Numerator, Meter.Denominator);
			const int32 BeatTicks = (4 * Map.GetTicksPerQuarterNote()) / Meter.Denominator;
			const int32 BarTicks = Meter.Numerator * BeatTicks;
			const FString What = FString::Printf(TEXT("%d/%d"), Meter.Numerator, Meter.Denominator);

			for (const int32 Tick : { -1, -BarTicks / 2, -BarTicks - 1 })
			{
				int32 BarIndex = 0;
				int32 BeatInBar = 0;
				int32 TickInBeat = 0;
				int32 BeatsPerBar = 0;
				int32 TicksPerBeat = 0;
				Map.TickToBarBeatTickIncludingCountIn(Tick, BarIndex, BeatInBar, TickInBeat, &BeatsPerBar, &TicksPerBeat);
				TestEqual(FString::Printf(TEXT("%s: bar map's beat at tick %d"), *What, Tick), TicksPerBeat, BeatTicks);
				TestEqual(FString::Printf(TEXT("%s: bar map's bar at tick %d"), *What, Tick), BeatsPerBar * TicksPerBeat, BarTicks);
				TestEqual(FString::Printf(TEXT("%s: beat subdivision at tick %d"), *What, Tick),
					Map.SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::Beat, Tick), BeatTicks);
				TestEqual(FString::Printf(TEXT("%s: bar subdivision at tick %d"), *What, Tick),
					Map.SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::Bar, Tick), BarTicks);
				TestEqual(FString::Printf(TEXT("%s: fractional beat at tick %d"), *What, Tick),
					Map.TickToFractionalBeatIncludingCountIn(Tick), float(Tick) / BeatTicks);
				TestEqual(FString::Printf(TEXT("%s: beat at tick %d"), *What, Tick),
					Map.TickToBeatIncludingCountIn(Tick), FMath::FloorToInt32(float(Tick) / BeatTicks));
				TestEqual(FString::Printf(TEXT("%s: bar at tick %d"), *What, Tick),
					Map.TickToBarIncludingCountIn(Tick), FMath::FloorToInt32(float(Tick) / BarTicks));
			}

			// Two thirds of the way through count-in bar 0 is nearest bar 1's line.
			const FMusicTimestamp TwoThirdsThroughBar(0, 1.0f + (2.0f * Meter.Numerator) / 3.0f);
			TestEqual(*(What + TEXT(": count-in timestamp quantized to the bar")),
				Map.CalculateMidiTick(TwoThirdsThroughBar, EMidiClockSubdivisionQuantization::Bar), Map.MusicTimestampBarToTick(1));

			// Beat 2.4 of a count-in bar is nearest beat 2.
			TestEqual(*(What + TEXT(": count-in timestamp quantized to the beat")),
				Map.CalculateMidiTick(FMusicTimestamp(0, 2.4f), EMidiClockSubdivisionQuantization::Beat),
				FMath::RoundToInt32(Map.MusicTimestampToTick(FMusicTimestamp(0, 2.0f))));
		}

		return true;
	}
}

#endif
