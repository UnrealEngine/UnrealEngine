// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "HarmonixMidi/MidiConstants.h"
#include "HarmonixMidi/MidiSongPos.h"
#include "HarmonixMidi/SongMaps.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace HarmonixMidiTests::MidiSongPosTests
{
	// 120 BPM in 4/4 from bar 1, so a quarter note is a beat and every half second is a beat.
	FSongMaps MakeMaps()
	{
		FSongMaps Maps;
		Maps.AddTimeSignatureAtBarIncludingCountIn(0, 4, 4);
		Maps.AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(120.0f), 0);
		return Maps;
	}

	void CheckSongPos(FAutomationTestBase& Test, const FMidiSongPos& SongPos, float ExpectedSeconds, float ExpectedBars,
		float ExpectedBeats, int32 ExpectedBar, float ExpectedBeat, const TCHAR* What)
	{
		Test.TestEqual(FString::Printf(TEXT("%s: SecondsIncludingCountIn"), What), SongPos.SecondsIncludingCountIn, ExpectedSeconds, 0.001f);
		Test.TestEqual(FString::Printf(TEXT("%s: BarsIncludingCountIn"), What), SongPos.BarsIncludingCountIn, ExpectedBars, 0.001f);
		Test.TestEqual(FString::Printf(TEXT("%s: BeatsIncludingCountIn"), What), SongPos.BeatsIncludingCountIn, ExpectedBeats, 0.001f);
		Test.TestEqual(FString::Printf(TEXT("%s: Timestamp.Bar"), What), SongPos.Timestamp.Bar, ExpectedBar);
		Test.TestEqual(FString::Printf(TEXT("%s: Timestamp.Beat"), What), SongPos.Timestamp.Beat, ExpectedBeat, 0.001f);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiSongPosSetByMsWithMapsTest,
		"Harmonix.Midi.MidiSongPos.SetByMs.WithSongMaps",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiSongPosSetByMsWithMapsTest,
		"Harmonix.Midi.MidiSongPos.SetByMs.WithSongMaps",
		"[MustPass]")
	bool FMidiSongPosSetByMsWithMapsTest::RunTest(const FString&)
	{
		const FSongMaps Maps = MakeMaps();

		// 2.5 seconds at 120 BPM is 5 beats: bar 2, beat 2.
		FMidiSongPos SongPos;
		SongPos.SetByMs(2500.0f, Maps);
		CheckSongPos(*this, SongPos, 2.5f, 1.25f, 5.0f, 2, 2.0f, TEXT("SetByMs 2500 ms"));

		// Setting a reused position must overwrite every field, not keep the earlier one's.
		SongPos.SetByMs(1000.0f, Maps);
		CheckSongPos(*this, SongPos, 1.0f, 0.5f, 2.0f, 1, 3.0f, TEXT("SetByMs 1000 ms after 2500 ms"));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiSongPosSetByTickTest,
		"Harmonix.Midi.MidiSongPos.SetByTick.WithSongMaps",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiSongPosSetByTickTest,
		"Harmonix.Midi.MidiSongPos.SetByTick.WithSongMaps",
		"[MustPass]")
	bool FMidiSongPosSetByTickTest::RunTest(const FString&)
	{
		const FSongMaps Maps = MakeMaps();
		const float TicksPerBeat = (float)Maps.GetTicksPerQuarterNote();

		// 5 beats in is 2.5 seconds: bar 2, beat 2.
		FMidiSongPos SongPos;
		SongPos.SetByTick(5.0f * TicksPerBeat, Maps);
		CheckSongPos(*this, SongPos, 2.5f, 1.25f, 5.0f, 2, 2.0f, TEXT("SetByTick 5 beats"));

		// Setting a reused position must overwrite every field, not keep the earlier one's.
		SongPos.SetByTick(9.0f * TicksPerBeat, Maps);
		CheckSongPos(*this, SongPos, 4.5f, 2.25f, 9.0f, 3, 2.0f, TEXT("SetByTick 9 beats after 5 beats"));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiSongPosSetByMsWithoutMapsTest,
		"Harmonix.Midi.MidiSongPos.SetByMs.WithoutSongMaps",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiSongPosSetByMsWithoutMapsTest,
		"Harmonix.Midi.MidiSongPos.SetByMs.WithoutSongMaps",
		"[MustPass]")
	bool FMidiSongPosSetByMsWithoutMapsTest::RunTest(const FString&)
	{
		// 1 second at 60 BPM in 4/4 is 1 beat: bar 1, beat 2.
		FMidiSongPos SongPos;
		SongPos.SetByMs(1000.0f, 60.0f, FTimeSignature{4, 4}, 1);
		CheckSongPos(*this, SongPos, 1.0f, 0.25f, 1.0f, 1, 2.0f, TEXT("SetByMs 1000 ms at 60 BPM"));

		// 7 seconds at 60 BPM is 7 beats: bar 2, beat 4.
		SongPos.SetByMs(7000.0f, 60.0f, FTimeSignature{4, 4}, 1);
		CheckSongPos(*this, SongPos, 7.0f, 1.75f, 7.0f, 2, 4.0f, TEXT("SetByMs 7000 ms at 60 BPM after 1000 ms"));

		// In 2/2 the beat is a half note: 2 seconds at 60 quarter notes per minute is 1 beat, with a one-bar count-in.
		SongPos.SetByMs(2000.0f, 60.0f, FTimeSignature{2, 2}, 0);
		CheckSongPos(*this, SongPos, 2.0f, 0.5f, 1.0f, 0, 2.0f, TEXT("SetByMs 2000 ms at 60 BPM in 2/2"));
		TestEqual(TEXT("SetByMs 2000 ms at 60 BPM in 2/2: SecondsFromBarOne"), SongPos.SecondsFromBarOne, -2.0f, 0.001f);

		// A 0/0 time signature has no beats: bars and beats are 0, not a divide by zero.
		SongPos.SetByMs(1000.0f, 60.0f, FTimeSignature::Zero, 0);
		CheckSongPos(*this, SongPos, 1.0f, 0.0f, 0.0f, 0, 1.0f, TEXT("SetByMs 1000 ms at 60 BPM in 0/0"));
		TestEqual(TEXT("SetByMs 1000 ms at 60 BPM in 0/0: SecondsFromBarOne"), SongPos.SecondsFromBarOne, 1.0f, 0.001f);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiSongPosRatesTest,
		"Harmonix.Midi.MidiSongPos.Rates",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiSongPosRatesTest,
		"Harmonix.Midi.MidiSongPos.Rates",
		"[MustPass]")
	bool FMidiSongPosRatesTest::RunTest(const FString&)
	{
		const FSongMaps Maps = MakeMaps();

		// At authored speed, 120 BPM in 4/4 is 2 beats and half a bar per second either way.
		FMidiSongPos SongPos;
		SongPos.SetByMs(1000.0f, Maps);
		TestEqual(TEXT("Default Speed"), SongPos.Speed, 1.0f);
		TestEqual(TEXT("1x: GetBeatsPerSecond"), SongPos.GetBeatsPerSecond(), 2.0f, 0.001f);
		TestEqual(TEXT("1x: GetBarsPerSecond"), SongPos.GetBarsPerSecond(), 0.5f, 0.001f);
		TestEqual(TEXT("1x: GetSecondsPerBeat"), SongPos.GetSecondsPerBeat(), 0.5f, 0.001f);
		TestEqual(TEXT("1x: GetSecondsPerBar"), SongPos.GetSecondsPerBar(), 2.0f, 0.001f);

		// At half speed, the plain rates halve and the authored ones hold.
		SongPos.SetByMs(1000.0f, Maps, 0.5f);
		TestEqual(TEXT("0.5x: GetBeatsPerMinute"), SongPos.GetBeatsPerMinute(), 60.0f, 0.001f);
		TestEqual(TEXT("0.5x: GetAuthoredBeatsPerMinute"), SongPos.GetAuthoredBeatsPerMinute(), 120.0f, 0.001f);
		TestEqual(TEXT("0.5x: GetBeatsPerSecond"), SongPos.GetBeatsPerSecond(), 1.0f, 0.001f);
		TestEqual(TEXT("0.5x: GetAuthoredBeatsPerSecond"), SongPos.GetAuthoredBeatsPerSecond(), 2.0f, 0.001f);
		TestEqual(TEXT("0.5x: GetBarsPerSecond"), SongPos.GetBarsPerSecond(), 0.25f, 0.001f);
		TestEqual(TEXT("0.5x: GetAuthoredBarsPerSecond"), SongPos.GetAuthoredBarsPerSecond(), 0.5f, 0.001f);
		TestEqual(TEXT("0.5x: GetSecondsPerBeat"), SongPos.GetSecondsPerBeat(), 1.0f, 0.001f);
		TestEqual(TEXT("0.5x: GetAuthoredSecondsPerBeat"), SongPos.GetAuthoredSecondsPerBeat(), 0.5f, 0.001f);
		TestEqual(TEXT("0.5x: GetSecondsPerBar"), SongPos.GetSecondsPerBar(), 4.0f, 0.001f);
		TestEqual(TEXT("0.5x: GetAuthoredSecondsPerBar"), SongPos.GetAuthoredSecondsPerBar(), 2.0f, 0.001f);

		// Stopped, the plain rates are 0 and the seconds-per getters 0 rather than infinity.
		SongPos.SetByMs(1000.0f, Maps, 0.0f);
		TestEqual(TEXT("0x: GetBeatsPerSecond"), SongPos.GetBeatsPerSecond(), 0.0f);
		TestEqual(TEXT("0x: GetSecondsPerBeat"), SongPos.GetSecondsPerBeat(), 0.0f);
		TestEqual(TEXT("0x: GetAuthoredSecondsPerBeat"), SongPos.GetAuthoredSecondsPerBeat(), 0.5f, 0.001f);

		// A reused position takes the new rate, and Reset goes back to 1.
		SongPos.SetByTick(0.0f, Maps);
		TestEqual(TEXT("SetByTick without a rate"), SongPos.Speed, 1.0f);
		SongPos.Speed = 2.0f;
		SongPos.Reset();
		TestEqual(TEXT("Reset"), SongPos.Speed, 1.0f);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
