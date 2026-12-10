// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "HarmonixMidi/BarMap.h"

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
}

#endif
