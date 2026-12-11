// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/BinarySearch.h"
#include "Logging/LogMacros.h"
#include "Misc/AutomationTest.h"
#include "HarmonixMidi/MidiFile.h"
#include "HarmonixMidi/MusicTimeInterval.h"

#if WITH_DEV_AUTOMATION_TESTS

DEFINE_LOG_CATEGORY_STATIC(LogSongMapsTest, Log, All);

namespace HarmonixMidiTests::SongMaps
{

	static constexpr bool GLogQualtizationDetails = false;

	void LogQuantizationDetails(const ISongMapEvaluator& Map, int32 OriginalTick, int32 QuantizedTick, EMidiClockSubdivisionQuantization ResultDivision)
	{
		int32 BarIndex = 0;
		int32 BeatInBar = 0;
		int32 TickIndexInBeat = 0;
		Map.TickToBarBeatTick(QuantizedTick, BarIndex, BeatInBar, TickIndexInBeat);
		UE_LOGF(LogSongMapsTest, Log, "Tick -> %d: Quantized %ls to %d, Division = %ls -> %d | %d | %d", OriginalTick, (QuantizedTick < OriginalTick ? TEXT("^") : TEXT("v")), QuantizedTick, *StaticEnum<EQuartzCommandQuantization>()->GetDisplayNameTextByIndex((int32)ResultDivision).ToString(), BarIndex, BeatInBar, TickIndexInBeat);
	}

	TSharedPtr<FMidiFileData> BuildMidiWithOneTimeSigature(int32 Numerator, int32 Denominator)
	{
		TSharedPtr<FMidiFileData> MidiData = MakeShared<FMidiFileData>();
		check(MidiData);

		// make 97bpm, 4/4  tempo map...
		MidiData->SongMaps.EmptyAllMaps();
		MidiData->Tracks.Empty();

		MidiData->Tracks.Add(FMidiTrack(TEXT("conductor")));
		MidiData->Tracks[0].AddEvent(FMidiEvent(0, FMidiMsg(Numerator, Denominator)));
		MidiData->SongMaps.AddTimeSignatureAtBarIncludingCountIn(0, Numerator, Denominator);
		const int32 MidiTempo = Harmonix::Midi::Constants::BPMToMidiTempo(97.0f);
		MidiData->Tracks[0].AddEvent(FMidiEvent(0, FMidiMsg(MidiTempo)));
		MidiData->SongMaps.AddTempoInfoPoint(MidiTempo, 0);
		MidiData->Tracks[0].Sort();
		MidiData->ConformToLength(std::numeric_limits<int32>::max());

		return MidiData;
	}


	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsFourFour,
		"Harmonix.Midi.SongMaps.QuantizeToAny.4/4",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTestSongMapsFourFour,
		"Harmonix.Midi.SongMaps.QuantizeToAny.4/4",
		"[MustPass]")
		bool FTestSongMapsFourFour::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMidiWithOneTimeSigature(4,4);
		const FSongMaps& SongMaps = MidiData->SongMaps;
		for (int32 i = 0; i < SongMaps.GetTicksPerQuarterNote() * 7; i+=10)
		{
			EMidiClockSubdivisionQuantization ResultDivision = EMidiClockSubdivisionQuantization::Bar;
			int32 QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Nearest, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Down, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Up, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsFiveEight,
		"Harmonix.Midi.SongMaps.QuantizeToAny.5/8",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTestSongMapsFiveEight,
		"Harmonix.Midi.SongMaps.QuantizeToAny.5/8",
		"[MustPass]")
		bool FTestSongMapsFiveEight::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMidiWithOneTimeSigature(5, 8);
		const FSongMaps& SongMaps = MidiData->SongMaps;
		for (int32 i = 0; i < SongMaps.GetTicksPerQuarterNote() * 7; i += 10)
		{
			EMidiClockSubdivisionQuantization ResultDivision = EMidiClockSubdivisionQuantization::Bar;
			int32 QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Nearest, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Down, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Up, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsThreeTwo,
		"Harmonix.Midi.SongMaps.QuantizeToAny.3/2",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTestSongMapsThreeTwo,
		"Harmonix.Midi.SongMaps.QuantizeToAny.3/2",
		"[MustPass]")
		bool FTestSongMapsThreeTwo::RunTest(const FString&)
	{
		const TSharedPtr<FMidiFileData> MidiData = BuildMidiWithOneTimeSigature(3, 2);
		const FSongMaps& SongMaps = MidiData->SongMaps;
		for (int32 i = 0; i < SongMaps.GetTicksPerQuarterNote() * 7; i += 10)
		{
			EMidiClockSubdivisionQuantization ResultDivision = EMidiClockSubdivisionQuantization::Bar;
			int32 QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Nearest, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Down, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Up, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, QuantizedTick) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
		}
		return true;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsMixedTimeSig,
		"Harmonix.Midi.SongMaps.QuantizeToAny.MixedTimeSignatures",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTestSongMapsMixedTimeSig,
		"Harmonix.Midi.SongMaps.QuantizeToAny.MixedTimeSignatures",
		"[MustPass]")
		bool FTestSongMapsMixedTimeSig::RunTest(const FString&)
	{
		TSharedPtr<FMidiFileData> MidiData = BuildMidiWithOneTimeSigature(4, 4);
		int32 TickAfterFirstBar = MidiData->TicksPerQuarterNote * 4;
		MidiData->Tracks[0].AddEvent(FMidiEvent(TickAfterFirstBar, FMidiMsg(5, 8)));
		MidiData->SongMaps.AddTimeSignatureAtBarIncludingCountIn(1, 5, 8);
		int32 TickAfterSecondBar = MidiData->TicksPerQuarterNote / 2 * 5 + TickAfterFirstBar;
		MidiData->Tracks[0].AddEvent(FMidiEvent(TickAfterSecondBar, FMidiMsg(3, 2)));
		MidiData->SongMaps.AddTimeSignatureAtBarIncludingCountIn(2, 3, 2);

		MidiData->Tracks[0].Sort();

		const FSongMaps& SongMaps = MidiData->SongMaps;

		// Check First Bar...
		for (int32 i = 0; i < TickAfterFirstBar; i += 10)
		{
			EMidiClockSubdivisionQuantization ResultDivision = EMidiClockSubdivisionQuantization::Bar;
			int32 QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Nearest, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Down, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Up, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), QuantizedTick % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
		}
		// Check Second Bar...
		for (int32 i = TickAfterFirstBar; i < TickAfterSecondBar; i += 10)
		{
			EMidiClockSubdivisionQuantization ResultDivision = EMidiClockSubdivisionQuantization::Bar;
			int32 QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Nearest, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), (QuantizedTick - TickAfterFirstBar) % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Down, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), (QuantizedTick - TickAfterFirstBar) % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Up, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), (QuantizedTick - TickAfterFirstBar) % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
		}
		// Check Third Bar...
		for (int32 i = TickAfterSecondBar; i < (TickAfterSecondBar + MidiData->TicksPerQuarterNote * 2 * 3); i += 10)
		{
			EMidiClockSubdivisionQuantization ResultDivision = EMidiClockSubdivisionQuantization::Bar;
			int32 QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Nearest, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), (QuantizedTick-TickAfterSecondBar) % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Down, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), (QuantizedTick - TickAfterSecondBar) % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
			QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(i, EMidiFileQuantizeDirection::Up, ResultDivision);
			UTEST_TRUE(TEXT("Got good quantization."), (QuantizedTick - TickAfterSecondBar) % SongMaps.SubdivisionToMidiTicks(ResultDivision, i) == 0);
			if (GLogQualtizationDetails)
			{
				LogQuantizationDetails(SongMaps, i, QuantizedTick, ResultDivision);
			}
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsLengthIsSubdivision,
		"Harmonix.Midi.SongMaps.LengthIsPerfectSubdivision",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTestSongMapsLengthIsSubdivision,
		"Harmonix.Midi.SongMaps.LengthIsPerfectSubdivision",
		"[MustPass]")
		bool FTestSongMapsLengthIsSubdivision::RunTest(const FString&)
	{
		TSharedPtr<FMidiFileData> MidiData = BuildMidiWithOneTimeSigature(4, 4);
		int32 TickOnDownbeatOfBar2 = MidiData->TicksPerQuarterNote * 4;
		MidiData->Tracks.Add(FMidiTrack("note-data"));
		{
			FMidiTrack& NoteTrack = MidiData->Tracks[1];
			NoteTrack.AddEvent(FMidiEvent(0, FMidiMsg::CreateNoteOn(0, 60, 127)));
			NoteTrack.AddEvent(FMidiEvent(TickOnDownbeatOfBar2, FMidiMsg::CreateNoteOff(0, 60)));
			NoteTrack.Sort();
			MidiData->ScanTracksForSongLengthChange();
		}

		UTEST_FALSE("MIDI file is NOT a perfect subdivision", MidiData->LengthIsAPerfectSubdivision());

		EMidiClockSubdivisionQuantization QuantizedDivision = EMidiClockSubdivisionQuantization::None;
		int32 TargetFixTick = MidiData->SongMaps.QuantizeTickToAnyNearestSubdivision(MidiData->SongMaps.GetSongLengthData().LengthTicks, EMidiFileQuantizeDirection::Nearest, QuantizedDivision);
	
		UTEST_TRUE("Quantized Length Is Correct", TargetFixTick == TickOnDownbeatOfBar2);
		UTEST_TRUE("Quantized Subdivision Is Correct", QuantizedDivision == EMidiClockSubdivisionQuantization::Bar);

		MidiData->Tracks[1] = FMidiTrack("note-data");
		{
			FMidiTrack& NoteTrack = MidiData->Tracks[1];
			NoteTrack.AddEvent(FMidiEvent(0, FMidiMsg::CreateNoteOn(0, 60, 127)));
			NoteTrack.AddEvent(FMidiEvent(TickOnDownbeatOfBar2 - 1, FMidiMsg::CreateNoteOff(0, 60)));
			NoteTrack.Sort();
			MidiData->ScanTracksForSongLengthChange();
		}

		UTEST_TRUE("MIDI file IS a perfect subdivision", MidiData->LengthIsAPerfectSubdivision());

		MidiData->Tracks[1] = FMidiTrack("note-data");
		{
			FMidiTrack& NoteTrack = MidiData->Tracks[1];
			NoteTrack.AddEvent(FMidiEvent(0, FMidiMsg::CreateNoteOn(0, 60, 127)));
			NoteTrack.AddEvent(FMidiEvent(TickOnDownbeatOfBar2 - MidiData->SongMaps.SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::ThirtySecondNote, 0), FMidiMsg::CreateNoteOff(0, 60)));
			NoteTrack.Sort();
			MidiData->ScanTracksForSongLengthChange();
		}

		UTEST_FALSE("MIDI file is NOT a perfect subdivision", MidiData->LengthIsAPerfectSubdivision());

		MidiData->Tracks[1] = FMidiTrack("note-data");
		{
			FMidiTrack& NoteTrack = MidiData->Tracks[1];
			NoteTrack.AddEvent(FMidiEvent(0, FMidiMsg::CreateNoteOn(0, 60, 127)));
			NoteTrack.AddEvent(FMidiEvent(TickOnDownbeatOfBar2 - 1 - MidiData->SongMaps.SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::ThirtySecondNote, 0), FMidiMsg::CreateNoteOff(0, 60)));
			NoteTrack.Sort();
			MidiData->ScanTracksForSongLengthChange();
		}

		UTEST_TRUE("MIDI file IS a perfect subdivision", MidiData->LengthIsAPerfectSubdivision());

		MidiData = BuildMidiWithOneTimeSigature(7, 8);
		TickOnDownbeatOfBar2 = MidiData->TicksPerQuarterNote / 2 * 7;
		MidiData->Tracks.Add(FMidiTrack("note-data"));
		{
			FMidiTrack& NoteTrack = MidiData->Tracks[1];
			NoteTrack.AddEvent(FMidiEvent(0, FMidiMsg::CreateNoteOn(0, 60, 127)));
			NoteTrack.AddEvent(FMidiEvent(TickOnDownbeatOfBar2, FMidiMsg::CreateNoteOff(0, 60)));
			NoteTrack.Sort();
			MidiData->ScanTracksForSongLengthChange();
		}

		UTEST_FALSE("MIDI file is NOT a perfect subdivision", MidiData->LengthIsAPerfectSubdivision());

		QuantizedDivision = EMidiClockSubdivisionQuantization::None;
		TargetFixTick = MidiData->SongMaps.QuantizeTickToAnyNearestSubdivision(MidiData->SongMaps.GetSongLengthData().LengthTicks, EMidiFileQuantizeDirection::Nearest, QuantizedDivision);

		UTEST_TRUE("Quantized Length Is Correct", TargetFixTick == TickOnDownbeatOfBar2);
		UTEST_TRUE("Quantized Subdivision Is Correct", QuantizedDivision == EMidiClockSubdivisionQuantization::Bar);

		MidiData->Tracks[1] = FMidiTrack("note-data");
		{
			FMidiTrack& NoteTrack = MidiData->Tracks[1];
			NoteTrack.AddEvent(FMidiEvent(0, FMidiMsg::CreateNoteOn(0, 60, 127)));
			NoteTrack.AddEvent(FMidiEvent(TickOnDownbeatOfBar2 - 1, FMidiMsg::CreateNoteOff(0, 60)));
			NoteTrack.Sort();
			MidiData->ScanTracksForSongLengthChange();
		}

		UTEST_TRUE("MIDI file IS a perfect subdivision", MidiData->LengthIsAPerfectSubdivision());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsMusicalTimeAtTick,
		"Harmonix.Midi.SongMaps.MusicalTimeAtTick",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsMusicalTimeAtTick::RunTest(const FString&)
	{
		for (int32 TicksPerQuarterNote : { MusicalTime::TicksPerQuarterNote, MusicalTime::TicksPerQuarterNote / 2 })
		{
			for (const TPair<int32, int32>& Meter : TArray<TPair<int32, int32>>{ { 4, 4 }, { 3, 2 }, { 7, 8 }, { 15, 16 } })
			{
				// The bar is counted from the start of the file, so a count-in must not move it.
				for (int32 StartBar : { 1, -1 })
				{
					const int32 Numerator = Meter.Key;
					const int32 Denominator = Meter.Value;

					FSongMaps SongMaps;
					SongMaps.Init(TicksPerQuarterNote);
					SongMaps.AddTimeSignatureAtBarIncludingCountIn(0, Numerator, Denominator);
					SongMaps.AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(97.0f), 0);
					SongMaps.SetStartBar(StartBar);

					const int32 MapTicksPerBar = TicksPerQuarterNote * 4 / Denominator * Numerator;
					const int32 TicksPerBeat = MusicalTime::TicksPerQuarterNote * 4 / Denominator;
					const int32 TicksPerBar = TicksPerBeat * Numerator;

					for (int32 WholeTick = -MapTicksPerBar; WholeTick < MapTicksPerBar * 2; ++WholeTick)
					{
						for (float Fraction : { 0.0f, 0.5f, 0.9990234375f })
						{
							const float Tick = WholeTick + Fraction;
							const int32 ExpectedBar = FMath::FloorToInt32(double(WholeTick) / MapTicksPerBar);
							const int32 ExpectedTickInBar = FMath::FloorToInt32((double(Tick) - ExpectedBar * MapTicksPerBar) * MusicalTime::TicksPerQuarterNote / TicksPerQuarterNote);

							const FMusicalTime Actual = SongMaps.TickToMusicalTime(Tick);
							if (Actual.Bar != ExpectedBar || Actual.TickInBar != ExpectedTickInBar || Actual.TicksPerBar != TicksPerBar || Actual.TicksPerBeat != TicksPerBeat)
							{
								AddError(FString::Printf(TEXT("TPQN %d, %d/%d, start bar %d, tick %f: got bar %d tick %d of %d (beat %d), expected bar %d tick %d of %d (beat %d)"),
									TicksPerQuarterNote, Numerator, Denominator, StartBar, Tick,
									Actual.Bar, Actual.TickInBar, Actual.TicksPerBar, Actual.TicksPerBeat,
									ExpectedBar, ExpectedTickInBar, TicksPerBar, TicksPerBeat));
								return false;
							}
						}
					}

					// An interpolated position in the last fraction of a tick must stay in its bar.
					const float JustBeforeBarTwo = SongMaps.TickToBar(MapTicksPerBar - 0.25f);
					const FMusicalTime EndOfBar = SongMaps.BarToMusicalTime(JustBeforeBarTwo);
					UTEST_EQUAL(*FString::Printf(TEXT("TPQN %d, %d/%d, start bar %d, end of bar Bar"), TicksPerQuarterNote, Numerator, Denominator, StartBar), EndOfBar.Bar, 0);
					UTEST_TRUE(*FString::Printf(TEXT("TPQN %d, %d/%d, start bar %d, end of bar TickInBar < TicksPerBar"), TicksPerQuarterNote, Numerator, Denominator, StartBar), EndOfBar.TickInBar < EndOfBar.TicksPerBar);
				}
			}
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsTickAtMusicalTime,
		"Harmonix.Midi.SongMaps.TickAtMusicalTime",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsTickAtMusicalTime::RunTest(const FString&)
	{
		for (int32 TicksPerQuarterNote : { MusicalTime::TicksPerQuarterNote, MusicalTime::TicksPerQuarterNote / 2 })
		{
			for (const TPair<int32, int32>& Meter : TArray<TPair<int32, int32>>{ { 4, 4 }, { 3, 2 }, { 7, 8 }, { 15, 16 } })
			{
				const int32 Numerator = Meter.Key;
				const int32 Denominator = Meter.Value;

				FSongMaps SongMaps;
				SongMaps.Init(TicksPerQuarterNote);
				SongMaps.AddTimeSignatureAtBarIncludingCountIn(0, Numerator, Denominator);
				SongMaps.AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(97.0f), 0);

				const int32 MapTicksPerBar = TicksPerQuarterNote * 4 / Denominator * Numerator;
				const int32 TicksPerBeat = MusicalTime::TicksPerQuarterNote * 4 / Denominator;
				const int32 TicksPerBar = TicksPerBeat * Numerator;

				for (int32 Bar = -1; Bar < 2; ++Bar)
				{
					for (int32 TickInBar = 0; TickInBar < TicksPerBar; ++TickInBar)
					{
						const FMusicalTime Time(Bar, TickInBar, TicksPerBar, TicksPerBeat);
						const double ExactTick = double(Bar) * MapTicksPerBar + double(TickInBar) * TicksPerQuarterNote / MusicalTime::TicksPerQuarterNote;
						const int32 Down = SongMaps.MusicalTimeToTick(Time, EMidiFileQuantizeDirection::Down);
						const int32 Up = SongMaps.MusicalTimeToTick(Time, EMidiFileQuantizeDirection::Up);
						const int32 Nearest = SongMaps.MusicalTimeToTick(Time, EMidiFileQuantizeDirection::Nearest);
						if (Down != FMath::FloorToInt32(ExactTick) || Up != FMath::CeilToInt32(ExactTick) || Nearest != FMath::FloorToInt32(ExactTick + 0.5))
						{
							AddError(FString::Printf(TEXT("TPQN %d, %d/%d, bar %d tick %d (exact %f): got down %d, up %d, nearest %d"),
								TicksPerQuarterNote, Numerator, Denominator, Bar, TickInBar, ExactTick, Down, Up, Nearest));
							return false;
						}

						if (TicksPerQuarterNote == MusicalTime::TicksPerQuarterNote && SongMaps.TickToMusicalTime(Nearest) != Time)
						{
							AddError(FString::Printf(TEXT("%d/%d, bar %d tick %d does not round trip"), Numerator, Denominator, Bar, TickInBar));
							return false;
						}
					}
				}
			}
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsBeatLengthInEveryMeter,
		"Harmonix.Midi.SongMaps.BeatLengthInEveryMeter",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsBeatLengthInEveryMeter::RunTest(const FString&)
	{
		// At 60 BPM a quarter note is 1000 ms, and the beat is the denominator's note.
		constexpr int32 TicksPerQuarterNote = 480;
		for (const FTimeSignature& Meter : { FTimeSignature{4, 4}, FTimeSignature{6, 8}, FTimeSignature{3, 2}, FTimeSignature{2, 2} })
		{
			FSongMaps SongMaps;
			SongMaps.Init(TicksPerQuarterNote);
			SongMaps.AddTimeSignatureAtBarIncludingCountIn(0, Meter.Numerator, Meter.Denominator);
			SongMaps.AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(60.0f), 0);

			const float MsPerBeat = 1000.0f * 4.0f / Meter.Denominator;
			const FString What = FString::Printf(TEXT("%d/%d"), Meter.Numerator, Meter.Denominator);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": GetMsPerBeatAtTick")), SongMaps.GetMsPerBeatAtTick(0), MsPerBeat, 0.01f);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": GetMsPerBarAtTick")), SongMaps.GetMsPerBarAtTick(0.0f), MsPerBeat * Meter.Numerator, 0.01f);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": BeatToMs(2)")), SongMaps.BeatToMs(2.0f), MsPerBeat * 2.0f, 0.01f);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsIncrementTimestampAcrossMeters,
		"Harmonix.Midi.SongMaps.IncrementTimestampAcrossMeters",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsIncrementTimestampAcrossMeters::RunTest(const FString&)
	{
		// Bars 1-2 are 4/4, bar 3 is 3/4, and bar 4 on is 6/8.
		constexpr int32 TicksPerQuarterNote = 480;
		FSongMaps SongMaps;
		SongMaps.Init(TicksPerQuarterNote);
		SongMaps.AddTimeSignatureAtBarIncludingCountIn(0, 4, 4);
		SongMaps.AddTimeSignatureAtBarIncludingCountIn(2, 3, 4);
		SongMaps.AddTimeSignatureAtBarIncludingCountIn(3, 6, 8);
		SongMaps.AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(120.0f), 0);

		struct FCase
		{
			FMusicTimestamp From;
			EMidiClockSubdivisionQuantization Subdivision;
			int32 Count;
			FMusicTimestamp To;
			float ToTick;
		};
		const FCase Cases[] =
		{
			// 4 + 4 + 3 quarter notes.
			{ { 1, 1.0f }, EMidiClockSubdivisionQuantization::Bar, 3, { 4, 1.0f }, 11.0f * TicksPerQuarterNote },
			// Two quarter-note beats to the 3/4 bar, then one.
			{ { 2, 3.0f }, EMidiClockSubdivisionQuantization::Beat, 3, { 3, 2.0f }, 9.0f * TicksPerQuarterNote },
			// The last 3/4 beat, then eighth-note beats in 6/8.
			{ { 3, 3.0f }, EMidiClockSubdivisionQuantization::Beat, 3, { 4, 3.0f }, 12.0f * TicksPerQuarterNote },
			{ { 2, 1.0f }, EMidiClockSubdivisionQuantization::Bar, 0, { 2, 1.0f }, 4.0f * TicksPerQuarterNote },
			// Back across the 3/4 bar, then a 4/4 one.
			{ { 4, 1.0f }, EMidiClockSubdivisionQuantization::Bar, -2, { 2, 1.0f }, 4.0f * TicksPerQuarterNote },
			// 4 + 4 + 3 quarter notes, then 997 bars of 6/8 at 3 quarter notes each, and back.
			{ { 1, 1.0f }, EMidiClockSubdivisionQuantization::Bar, 1000, { 1001, 1.0f }, 3002.0f * TicksPerQuarterNote },
			{ { 1001, 1.0f }, EMidiClockSubdivisionQuantization::Bar, -1000, { 1, 1.0f }, 0.0f },
		};
		for (const FCase& Case : Cases)
		{
			const FMusicTimestamp To = SongMaps.IncrementTimestampByInterval(Case.From,
				FMusicTimeInterval{ Case.Subdivision, EMidiClockSubdivisionQuantization::Beat, Case.Count, 0 });
			const FString What = FString::Printf(TEXT("%d subdivisions from %d|%.2f"), Case.Count, Case.From.Bar, Case.From.Beat);
			UTEST_EQUAL(*(What + TEXT(": bar")), To.Bar, Case.To.Bar);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": beat")), To.Beat, Case.To.Beat, 0.001f);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": tick")), SongMaps.MusicTimestampToTick(To), Case.ToTick, 0.5f);
		}

		struct FOffsetCase
		{
			FMusicTimestamp From;
			int32 OffsetBeats;
			FMusicTimestamp To;
			float ToTick;
		};
		// Offsets in beats, wrapped to within one bar.
		const FOffsetCase OffsetCases[] =
		{
			// Two quarter-note beats into the 3/4 bar.
			{ { 3, 1.0f }, 2, { 3, 3.0f }, 10.0f * TicksPerQuarterNote },
			// Five beats run past the 4/4 bar they start in, so they wrap by its length.
			{ { 2, 3.0f }, 5, { 2, 4.0f }, 7.0f * TicksPerQuarterNote },
			// Seven beats are the 4/4 bar and then the 3/4 one, so nothing is left.
			{ { 2, 1.0f }, 7, { 2, 1.0f }, 4.0f * TicksPerQuarterNote },
			// Back from 6/8 into the 3/4 bar.
			{ { 4, 1.0f }, -1, { 3, 3.0f }, 10.0f * TicksPerQuarterNote },
			{ { 3, 2.0f }, 0, { 3, 2.0f }, 9.0f * TicksPerQuarterNote },
		};
		for (const FOffsetCase& Case : OffsetCases)
		{
			const FMusicTimestamp To = SongMaps.IncrementTimestampByOffset(Case.From,
				FMusicTimeInterval{ EMidiClockSubdivisionQuantization::Bar, EMidiClockSubdivisionQuantization::Beat, 1, Case.OffsetBeats });
			const FString What = FString::Printf(TEXT("%d beat offset from %d|%.2f"), Case.OffsetBeats, Case.From.Bar, Case.From.Beat);
			UTEST_EQUAL(*(What + TEXT(": bar")), To.Bar, Case.To.Bar);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": beat")), To.Beat, Case.To.Beat, 0.001f);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": tick")), SongMaps.MusicTimestampToTick(To), Case.ToTick, 0.5f);
		}

		// None has no length.
		const FMusicTimestamp From{ 2, 3.0f };
		const FMusicTimestamp NoInterval = SongMaps.IncrementTimestampByInterval(From,
			FMusicTimeInterval{ EMidiClockSubdivisionQuantization::None, EMidiClockSubdivisionQuantization::Beat, 3, 0 });
		UTEST_NEARLY_EQUAL("None interval", SongMaps.MusicTimestampToTick(NoInterval), 6.0f * TicksPerQuarterNote, 0.5f);
		const FMusicTimestamp NoOffset = SongMaps.IncrementTimestampByOffset(From,
			FMusicTimeInterval{ EMidiClockSubdivisionQuantization::Bar, EMidiClockSubdivisionQuantization::None, 1, 3 });
		UTEST_NEARLY_EQUAL("None offset", SongMaps.MusicTimestampToTick(NoOffset), 6.0f * TicksPerQuarterNote, 0.5f);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsSubdivisionWithZeroTimeSignature,
		"Harmonix.Midi.SongMaps.SubdivisionWithZeroTimeSignature",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsSubdivisionWithZeroTimeSignature::RunTest(const FString&)
	{
		// A zero in a time signature is filled in with 4, for subdivisions and through the bare constant.
		constexpr int32 TicksPerQuarterNote = 480;
		struct FCase
		{
			FTimeSignature Meter;
			int32 BarTicks;
			int32 BeatTicks;
		};
		const FCase Cases[] =
		{
			{ { 0, 4 }, 4 * TicksPerQuarterNote, TicksPerQuarterNote },
			{ { 4, 0 }, 4 * TicksPerQuarterNote, TicksPerQuarterNote },
			{ { 0, 0 }, 4 * TicksPerQuarterNote, TicksPerQuarterNote },
			{ { 0, 8 }, 2 * TicksPerQuarterNote, TicksPerQuarterNote / 2 },
			{ { 3, 0 }, 3 * TicksPerQuarterNote, TicksPerQuarterNote },
		};
		for (const FCase& Case : Cases)
		{
			FSongMaps SongMaps;
			SongMaps.Init(TicksPerQuarterNote);
			SongMaps.AddTimeSignatureAtBarIncludingCountIn(0, Case.Meter.Numerator, Case.Meter.Denominator);
			const FString What = FString::Printf(TEXT("%d/%d"), Case.Meter.Numerator, Case.Meter.Denominator);
			UTEST_EQUAL(*(What + TEXT(": bar")), SongMaps.SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::Bar, 0), Case.BarTicks);
			UTEST_EQUAL(*(What + TEXT(": beat")), SongMaps.SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::Beat, 0), Case.BeatTicks);
			UTEST_EQUAL(*(What + TEXT(": bare bar")),
				Harmonix::Midi::Constants::SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::Bar, Case.Meter, TicksPerQuarterNote), Case.BarTicks);
			UTEST_TRUE(*(What + TEXT(": stored filled in")), *SongMaps.GetTimeSignatureAtTick(0) == Case.Meter.WithZerosFilled());
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsNearestSubdivisionBeforeZero,
		"Harmonix.Midi.SongMaps.NearestSubdivisionBeforeZero",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsNearestSubdivisionBeforeZero::RunTest(const FString&)
	{
		// A tick before zero falls between the grid line below it and zero, with or without a bar map.
		constexpr int32 TicksPerQuarterNote = 480;
		FSongMaps FourFour;
		FourFour.Init(TicksPerQuarterNote);
		FourFour.AddTimeSignatureAtBarIncludingCountIn(0, 4, 4);
		FSongMaps NoBarMap;
		NoBarMap.Init(TicksPerQuarterNote);

		struct FCase
		{
			EMidiClockSubdivisionQuantization Division;
			int32 TicksInSubdivision;
		};
		const FCase Cases[] =
		{
			{ EMidiClockSubdivisionQuantization::Bar, TicksPerQuarterNote * 4 },
			{ EMidiClockSubdivisionQuantization::Beat, TicksPerQuarterNote },
			{ EMidiClockSubdivisionQuantization::EighthNote, TicksPerQuarterNote / 2 },
		};

		for (const FSongMaps* SongMaps : { &FourFour, &NoBarMap })
		{
			for (const FCase& Case : Cases)
			{
				int32 LowerTick = 0;
				int32 UpperTick = 0;
				SongMaps->GetTicksForNearestSubdivision(-100, Case.Division, LowerTick, UpperTick);
				const FString What = FString::Printf(TEXT("%s, %d-tick subdivision"), SongMaps == &NoBarMap ? TEXT("no bar map") : TEXT("4/4"), Case.TicksInSubdivision);
				UTEST_EQUAL(*(What + TEXT(": LowerTick")), LowerTick, -Case.TicksInSubdivision);
				UTEST_EQUAL(*(What + TEXT(": UpperTick")), UpperTick, 0);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsAnyNearestSubdivisionInCountIn,
		"Harmonix.Midi.SongMaps.AnyNearestSubdivisionInCountIn",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsAnyNearestSubdivisionInCountIn::RunTest(const FString&)
	{
		// A count-in tick just past a count-in bar line snaps to that line on the first time signature's grid.
		constexpr int32 TicksPerQuarterNote = 480;
		for (const FTimeSignature& Meter : { FTimeSignature{ 3, 4 }, FTimeSignature{ 6, 8 } })
		{
			FSongMaps SongMaps;
			SongMaps.Init(TicksPerQuarterNote);
			SongMaps.AddTimeSignatureAtBarIncludingCountIn(0, Meter.Numerator, Meter.Denominator);
			const int32 BarTicks = Meter.Numerator * (4 * TicksPerQuarterNote) / Meter.Denominator;
			const FString What = FString::Printf(TEXT("%d/%d"), Meter.Numerator, Meter.Denominator);

			EMidiClockSubdivisionQuantization Division = EMidiClockSubdivisionQuantization::None;
			const int32 QuantizedTick = SongMaps.QuantizeTickToAnyNearestSubdivision(-BarTicks + 10, EMidiFileQuantizeDirection::Nearest, Division);
			UTEST_EQUAL(*(What + TEXT(": quantized tick")), QuantizedTick, -BarTicks);
			UTEST_TRUE(*(What + TEXT(": snapped to the bar")), Division == EMidiClockSubdivisionQuantization::Bar);

			const FMusicTimestamp Timestamp = SongMaps.TickToMusicTimestamp(float(QuantizedTick));
			UTEST_EQUAL(*(What + TEXT(": the bar map has a bar line there")), Timestamp.Bar, 0);
			UTEST_NEARLY_EQUAL(*(What + TEXT(": on beat 1")), Timestamp.Beat, 1.0f, 0.001f);
		}
		return true;
	}

	namespace BeatRoundTrip
	{
		constexpr int32 TicksPerQuarterNote = 480;

		// Each beat's start tick, then the end of the last beat.
		TArray<int32> MakeBeatTicks(const TArray<FTimeSignature>& Meters)
		{
			TArray<int32> BeatTicks;
			int32 Tick = 0;
			for (const FTimeSignature& Meter : Meters)
			{
				for (int32 BeatInBar = 0; BeatInBar < Meter.Numerator; ++BeatInBar)
				{
					BeatTicks.Add(Tick);
					Tick += TicksPerQuarterNote * 4 / Meter.Denominator;
				}
			}
			BeatTicks.Add(Tick);
			return BeatTicks;
		}

		// Delays every odd beat by a third of its length, so the beat map leaves the time signature's grid.
		TArray<int32> SwingBeatTicks(TArray<int32> BeatTicks)
		{
			for (int32 Beat = 1; Beat < BeatTicks.Num() - 1; Beat += 2)
			{
				BeatTicks[Beat] += (BeatTicks[Beat + 1] - BeatTicks[Beat]) / 3;
			}
			return BeatTicks;
		}

		// Past either end, the nearest beat's length carries on.
		float ExpectedBeatAtTick(const TArray<int32>& BeatTicks, float Tick)
		{
			const int32 Beat = FMath::Clamp(int32(Algo::UpperBound(BeatTicks, FMath::FloorToInt32(Tick))) - 1, 0, BeatTicks.Num() - 2);
			return Beat + (Tick - BeatTicks[Beat]) / float(BeatTicks[Beat + 1] - BeatTicks[Beat]);
		}

		// Past either end, the nearest beat's length carries on.
		float ExpectedTickAtBeat(const TArray<int32>& BeatTicks, float Beat)
		{
			const int32 WholeBeat = FMath::Clamp(FMath::FloorToInt32(Beat), 0, BeatTicks.Num() - 2);
			return BeatTicks[WholeBeat] + (Beat - WholeBeat) * (BeatTicks[WholeBeat + 1] - BeatTicks[WholeBeat]);
		}

		void AddBarMap(FSongMaps& SongMaps, const TArray<FTimeSignature>& Meters, int32 StartBar)
		{
			for (int32 Bar = 0; Bar < Meters.Num(); ++Bar)
			{
				if (Bar == 0 || Meters[Bar] != Meters[Bar - 1])
				{
					SongMaps.AddTimeSignatureAtBarIncludingCountIn(Bar, Meters[Bar].Numerator, Meters[Bar].Denominator);
				}
			}
			SongMaps.SetStartBar(StartBar);
		}

		void AddBeatMap(FSongMaps& SongMaps, const TArray<FTimeSignature>& Meters, const TArray<int32>& BeatTicks)
		{
			FBeatMap& BeatMap = SongMaps.GetBeatMap();
			int32 Beat = 0;
			for (const FTimeSignature& Meter : Meters)
			{
				for (int32 BeatInBar = 0; BeatInBar < Meter.Numerator; ++BeatInBar, ++Beat)
				{
					BeatMap.AddBeat(BeatInBar == 0 ? EMusicalBeatType::Downbeat : EMusicalBeatType::Normal, BeatTicks[Beat]);
				}
			}
			BeatMap.Finalize(BeatTicks.Last());
		}

		void MakeSongMaps(FSongMaps& SongMaps, const TArray<FTimeSignature>& Meters, const TArray<int32>& BeatTicks, bool bHasBeatMap, bool bHasBarMap, int32 StartBar)
		{
			SongMaps.Init(TicksPerQuarterNote);
			SongMaps.AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(120.0f), 0);
			SongMaps.AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(90.0f), 3000);
			if (bHasBarMap)
			{
				AddBarMap(SongMaps, Meters, StartBar);
			}
			if (bHasBeatMap)
			{
				AddBeatMap(SongMaps, Meters, BeatTicks);
			}
		}

		// Returns an error, or an empty string when TickToBeat and MsToBeat(TickToMs) find every beat.
		FString CheckTickToBeat(const FSongMaps& SongMaps, const TArray<int32>& BeatTicks)
		{
			for (int32 WholeTick = -2 * TicksPerQuarterNote; WholeTick < BeatTicks.Last() + 2 * TicksPerQuarterNote; WholeTick += 7)
			{
				const float Tick = WholeTick + 0.5f;
				const float Expected = ExpectedBeatAtTick(BeatTicks, Tick);
				const float BeatAtTick = SongMaps.TickToBeat(Tick);
				const float BeatAtMs = SongMaps.MsToBeat(SongMaps.TickToMs(Tick));
				if (!FMath::IsNearlyEqual(BeatAtTick, Expected, 1e-3f) || !FMath::IsNearlyEqual(BeatAtMs, Expected, 1e-3f))
				{
					return FString::Printf(TEXT("tick %f: TickToBeat %f, MsToBeat(TickToMs) %f, expected %f"), Tick, BeatAtTick, BeatAtMs, Expected);
				}
			}
			return FString();
		}

		// Returns an error, or an empty string when BeatToTick and BeatToMs find every beat and TickToBeat and MsToBeat invert them.
		FString CheckBeatToTick(const FSongMaps& SongMaps, const TArray<int32>& BeatTicks)
		{
			const int32 NumBeats = BeatTicks.Num() - 1;
			for (float Beat = -2.0f; Beat < NumBeats + 2; Beat += 0.25f)
			{
				const float ExpectedTick = ExpectedTickAtBeat(BeatTicks, Beat);
				const float Tick = SongMaps.BeatToTick(Beat);
				const float TickRoundTrip = SongMaps.TickToBeat(Tick);
				if (!FMath::IsNearlyEqual(Tick, ExpectedTick, 0.01f) || !FMath::IsNearlyEqual(TickRoundTrip, Beat, 1e-3f))
				{
					return FString::Printf(TEXT("beat %f: BeatToTick %f, expected %f, TickToBeat(BeatToTick) %f"), Beat, Tick, ExpectedTick, TickRoundTrip);
				}

				const float Ms = SongMaps.BeatToMs(Beat);
				const float ExpectedMs = SongMaps.TickToMs(ExpectedTick);
				const float MsRoundTrip = SongMaps.MsToBeat(Ms);
				if (!FMath::IsNearlyEqual(Ms, ExpectedMs, 0.01f) || !FMath::IsNearlyEqual(MsRoundTrip, Beat, 1e-3f))
				{
					return FString::Printf(TEXT("beat %f: BeatToMs %f, expected %f, MsToBeat(BeatToMs) %f"), Beat, Ms, ExpectedMs, MsRoundTrip);
				}
			}
			return FString();
		}

		// Returns an error, or an empty string when every tick finds its beat in the bar and the bar's beat count.
		FString CheckBeatInBar(const FSongMaps& SongMaps, const TArray<FTimeSignature>& Meters, const TArray<int32>& BeatTicks)
		{
			int32 FirstBeatInBar = 0;
			for (const FTimeSignature& Meter : Meters)
			{
				const int32 EndBeat = FirstBeatInBar + Meter.Numerator;
				for (int32 WholeTick = BeatTicks[FirstBeatInBar]; WholeTick < BeatTicks[EndBeat]; WholeTick += 7)
				{
					const float Tick = WholeTick + 0.5f;
					const float Ms = SongMaps.TickToMs(Tick);
					const float Expected = ExpectedBeatAtTick(BeatTicks, Tick) - FirstBeatInBar + 1.0f;
					const float BeatAtTick = SongMaps.GetBeatInBarAtTick(Tick);
					const float BeatAtMs = SongMaps.GetBeatInBarAtMs(Ms);
					if (!FMath::IsNearlyEqual(BeatAtTick, Expected, 1e-3f) || !FMath::IsNearlyEqual(BeatAtMs, Expected, 1e-3f))
					{
						return FString::Printf(TEXT("tick %f: GetBeatInBarAtTick %f, GetBeatInBarAtMs %f, expected %f"), Tick, BeatAtTick, BeatAtMs, Expected);
					}

					const int32 NumBeatsAtTick = SongMaps.GetNumBeatsInBarAtTick(WholeTick);
					const int32 NumBeatsAtMs = SongMaps.GetNumBeatsInBarAtMs(Ms);
					if (NumBeatsAtTick != Meter.Numerator || NumBeatsAtMs != Meter.Numerator)
					{
						return FString::Printf(TEXT("tick %f: GetNumBeatsInBarAtTick %d, GetNumBeatsInBarAtMs %d, expected %d"), Tick, NumBeatsAtTick, NumBeatsAtMs, Meter.Numerator);
					}
				}
				FirstBeatInBar = EndBeat;
			}
			return FString();
		}

		// Returns an error, or an empty string when there is no beat to convert to or from.
		FString CheckNoMaps(const FSongMaps& SongMaps)
		{
			if (SongMaps.TickToBeat(960.0f) != 0.0f || SongMaps.BeatToTick(2.0f) != 0.0f || SongMaps.BeatToMs(2.0f) != 0.0f)
			{
				return FString::Printf(TEXT("TickToBeat %f, BeatToTick %f, BeatToMs %f, expected 0"), SongMaps.TickToBeat(960.0f), SongMaps.BeatToTick(2.0f), SongMaps.BeatToMs(2.0f));
			}
			if (SongMaps.GetBeatInBarAtTick(960.0f) != 0.0f || SongMaps.GetNumBeatsInBarAtTick(960) != 0)
			{
				return FString::Printf(TEXT("GetBeatInBarAtTick %f, GetNumBeatsInBarAtTick %d, expected 0"), SongMaps.GetBeatInBarAtTick(960.0f), SongMaps.GetNumBeatsInBarAtTick(960));
			}
			// The empty FBeatMap counts quarter notes.
			if (SongMaps.GetBeatMap().GetFractionalBeatAtTick(960.0f) != 2.0f)
			{
				return FString::Printf(TEXT("empty FBeatMap at tick 960: %f, expected 2"), SongMaps.GetBeatMap().GetFractionalBeatAtTick(960.0f));
			}
			return FString();
		}

		FString Describe(const TArray<FTimeSignature>& Meters, bool bHasBeatMap, bool bSwung, bool bHasBarMap, int32 StartBar)
		{
			return FString::Printf(TEXT("%d/%d%s, %s, %s, start bar %d"),
				Meters[0].Numerator, Meters[0].Denominator, Meters.Last() != Meters[0] ? TEXT(" with a meter change") : TEXT(""),
				bHasBeatMap ? (bSwung ? TEXT("swung beat map") : TEXT("beat map")) : TEXT("no beat map"), bHasBarMap ? TEXT("bar map") : TEXT("no bar map"), StartBar);
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsBeatRoundTrip,
		"Harmonix.Midi.SongMaps.BeatRoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsBeatRoundTrip::RunTest(const FString&)
	{
		using namespace BeatRoundTrip;

		// Beats are zero indexed from content start, so neither the maps present nor a count-in may move them.
		const TArray<TArray<FTimeSignature>> MetersPerBar =
		{
			{ FTimeSignature{4, 4}, FTimeSignature{4, 4}, FTimeSignature{4, 4}, FTimeSignature{4, 4} },
			{ FTimeSignature{6, 8}, FTimeSignature{6, 8}, FTimeSignature{6, 8}, FTimeSignature{6, 8} },
			{ FTimeSignature{4, 4}, FTimeSignature{4, 4}, FTimeSignature{3, 4}, FTimeSignature{3, 4}, FTimeSignature{3, 4} },
			{ FTimeSignature{4, 4}, FTimeSignature{4, 4}, FTimeSignature{6, 8}, FTimeSignature{6, 8} },
		};

		for (const TArray<FTimeSignature>& Meters : MetersPerBar)
		{
			const TArray<int32> GridTicks = MakeBeatTicks(Meters);
			const TArray<int32> SwungTicks = SwingBeatTicks(GridTicks);
			for (bool bHasBeatMap : { true, false })
			{
				// A swung beat map must win over the bar map's grid.
				for (bool bSwung : { false, true })
				{
					if (bSwung && !bHasBeatMap)
					{
						continue;
					}
					const TArray<int32>& BeatTicks = bSwung ? SwungTicks : GridTicks;
					for (bool bHasBarMap : { true, false })
					{
						for (int32 StartBar : { 1, 0, -1 })
						{
							FSongMaps SongMaps;
							MakeSongMaps(SongMaps, Meters, BeatTicks, bHasBeatMap, bHasBarMap, StartBar);

							const FString Error = bHasBeatMap || bHasBarMap
								? CheckTickToBeat(SongMaps, BeatTicks) + CheckBeatToTick(SongMaps, BeatTicks) + CheckBeatInBar(SongMaps, Meters, BeatTicks)
								: CheckNoMaps(SongMaps);
							if (!Error.IsEmpty())
							{
								AddError(Describe(Meters, bHasBeatMap, bSwung, bHasBarMap, StartBar) + TEXT(", ") + Error);
								return false;
							}
						}
					}
				}
			}
		}
		return true;
	}

	namespace BarRoundTrip
	{
		using namespace BeatRoundTrip;

		// Each bar's start tick, then the end of the last bar.
		TArray<int32> MakeBarTicks(const TArray<FTimeSignature>& Meters)
		{
			TArray<int32> BarTicks;
			int32 Tick = 0;
			for (const FTimeSignature& Meter : Meters)
			{
				BarTicks.Add(Tick);
				Tick += Meter.Numerator * TicksPerQuarterNote * 4 / Meter.Denominator;
			}
			BarTicks.Add(Tick);
			return BarTicks;
		}

		// Returns an error, or an empty string when TickToBar and MsToBar(TickToMs) find every bar.
		FString CheckTickToBar(const FSongMaps& SongMaps, const TArray<int32>& BarTicks)
		{
			const int32 FirstBarTicks = BarTicks[1] - BarTicks[0];
			const int32 LastBarTicks = BarTicks.Last() - BarTicks.Last(1);
			for (int32 WholeTick = -2 * FirstBarTicks; WholeTick < BarTicks.Last() + 2 * LastBarTicks; WholeTick += 7)
			{
				const float Tick = WholeTick + 0.5f;
				const float Expected = ExpectedBeatAtTick(BarTicks, Tick);
				const float BarAtTick = SongMaps.TickToBar(Tick);
				const float BarAtMs = SongMaps.MsToBar(SongMaps.TickToMs(Tick));
				if (!FMath::IsNearlyEqual(BarAtTick, Expected, 1e-4f) || !FMath::IsNearlyEqual(BarAtMs, Expected, 1e-4f))
				{
					return FString::Printf(TEXT("tick %f: TickToBar %f, MsToBar(TickToMs) %f, expected %f"), Tick, BarAtTick, BarAtMs, Expected);
				}
			}
			return FString();
		}

		// Returns an error, or an empty string when BarToTick and BarToMs find every bar and TickToBar and MsToBar invert them.
		FString CheckBarToTick(const FSongMaps& SongMaps, const TArray<int32>& BarTicks)
		{
			const int32 NumBars = BarTicks.Num() - 1;
			for (float Bar = -2.0f; Bar < NumBars + 2; Bar += 0.0625f)
			{
				const float ExpectedTick = ExpectedTickAtBeat(BarTicks, Bar);
				const float Tick = SongMaps.BarToTick(Bar);
				const float TickRoundTrip = SongMaps.TickToBar(Tick);
				if (!FMath::IsNearlyEqual(Tick, ExpectedTick, 0.01f) || !FMath::IsNearlyEqual(TickRoundTrip, Bar, 1e-4f))
				{
					return FString::Printf(TEXT("bar %f: BarToTick %f, expected %f, TickToBar(BarToTick) %f"), Bar, Tick, ExpectedTick, TickRoundTrip);
				}

				const float Ms = SongMaps.BarToMs(Bar);
				const float ExpectedMs = SongMaps.TickToMs(ExpectedTick);
				const float MsRoundTrip = SongMaps.MsToBar(Ms);
				if (!FMath::IsNearlyEqual(Ms, ExpectedMs, 0.01f) || !FMath::IsNearlyEqual(MsRoundTrip, Bar, 1e-4f))
				{
					return FString::Printf(TEXT("bar %f: BarToMs %f, expected %f, MsToBar(BarToMs) %f"), Bar, Ms, ExpectedMs, MsRoundTrip);
				}
			}
			return FString();
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestSongMapsBarRoundTrip,
		"Harmonix.Midi.SongMaps.BarRoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTestSongMapsBarRoundTrip::RunTest(const FString&)
	{
		using namespace BarRoundTrip;

		// Bars are zero indexed from content start, so neither a count-in nor a beat map may move them.
		const TArray<TArray<FTimeSignature>> MetersPerBar =
		{
			{ FTimeSignature{4, 4}, FTimeSignature{4, 4}, FTimeSignature{4, 4}, FTimeSignature{4, 4} },
			{ FTimeSignature{6, 8}, FTimeSignature{6, 8}, FTimeSignature{6, 8}, FTimeSignature{6, 8} },
			{ FTimeSignature{4, 4}, FTimeSignature{4, 4}, FTimeSignature{3, 4}, FTimeSignature{3, 4}, FTimeSignature{3, 4} },
			{ FTimeSignature{4, 4}, FTimeSignature{4, 4}, FTimeSignature{6, 8}, FTimeSignature{6, 8} },
		};

		for (const TArray<FTimeSignature>& Meters : MetersPerBar)
		{
			const TArray<int32> BarTicks = MakeBarTicks(Meters);
			const TArray<int32> GridTicks = MakeBeatTicks(Meters);
			const TArray<int32> SwungTicks = SwingBeatTicks(GridTicks);
			for (bool bHasBeatMap : { true, false })
			{
				for (bool bSwung : { false, true })
				{
					if (bSwung && !bHasBeatMap)
					{
						continue;
					}
					for (int32 StartBar : { 1, 0, -1 })
					{
						FSongMaps SongMaps;
						MakeSongMaps(SongMaps, Meters, bSwung ? SwungTicks : GridTicks, bHasBeatMap, true, StartBar);

						const FString Error = CheckTickToBar(SongMaps, BarTicks) + CheckBarToTick(SongMaps, BarTicks);
						if (!Error.IsEmpty())
						{
							AddError(Describe(Meters, bHasBeatMap, bSwung, true, StartBar) + TEXT(", ") + Error);
							return false;
						}
					}
				}
			}
		}
		return true;
	}
}
#endif