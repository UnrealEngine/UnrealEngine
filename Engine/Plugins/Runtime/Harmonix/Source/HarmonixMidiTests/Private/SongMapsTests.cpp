// Copyright Epic Games, Inc. All Rights Reserved.

#include "Logging/LogMacros.h"
#include "Misc/AutomationTest.h"
#include "HarmonixMidi/MidiFile.h"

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
		Map.TickToBarBeatTickIncludingCountIn(QuantizedTick, BarIndex, BeatInBar, TickIndexInBeat);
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

							const FMusicalTime Actual = SongMaps.GetMusicalTimeAtTick(Tick);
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
					const float JustBeforeBarTwo = SongMaps.TickToFractionalBarIncludingCountIn(MapTicksPerBar - 0.25f);
					const FMusicalTime EndOfBar = SongMaps.GetMusicalTimeAtFractionalBar(JustBeforeBarTwo);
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
						const int32 Down = SongMaps.GetTickAtMusicalTime(Time, EMidiFileQuantizeDirection::Down);
						const int32 Up = SongMaps.GetTickAtMusicalTime(Time, EMidiFileQuantizeDirection::Up);
						const int32 Nearest = SongMaps.GetTickAtMusicalTime(Time, EMidiFileQuantizeDirection::Nearest);
						if (Down != FMath::FloorToInt32(ExactTick) || Up != FMath::CeilToInt32(ExactTick) || Nearest != FMath::FloorToInt32(ExactTick + 0.5))
						{
							AddError(FString::Printf(TEXT("TPQN %d, %d/%d, bar %d tick %d (exact %f): got down %d, up %d, nearest %d"),
								TicksPerQuarterNote, Numerator, Denominator, Bar, TickInBar, ExactTick, Down, Up, Nearest));
							return false;
						}

						if (TicksPerQuarterNote == MusicalTime::TicksPerQuarterNote && SongMaps.GetMusicalTimeAtTick(Nearest) != Time)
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
			UTEST_NEARLY_EQUAL(*(What + TEXT(": GetMsAtBeat(2)")), SongMaps.GetMsAtBeat(2.0f), MsPerBeat * 2.0f, 0.01f);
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
}
#endif