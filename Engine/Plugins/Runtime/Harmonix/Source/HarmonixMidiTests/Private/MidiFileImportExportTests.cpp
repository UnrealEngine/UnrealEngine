// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MidiTestUtility.h"
#include "HarmonixMidi/MidiConstants.h"
#include "HarmonixMidi/MidiFile.h"
#include "HarmonixMidi/MidiTrack.h"
#include "HarmonixMidi/VarLenNumber.h"
#include "Logging/LogMacros.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"

#if WITH_DEV_AUTOMATION_TESTS

DEFINE_LOG_CATEGORY_STATIC(LogMIDITest, Log, All);

namespace HarmonixMidiTests::ImportExportTests
{
	using namespace Harmonix::Testing::Utility::MidiTestUtility;
		
		/**
	* Add some events to the input midi file for testing the ConformMidiFileLength() function
	* 
	************************
	* Midi File Structure: *
	************************
	*
	*For each Midi track / channel :
	*	1 Note On / Note Off pair will be added at the 1st beat of every bar, note duration is 1 beat(TicksPerQuarter)
	*For every EVEN bar number :
	*	1 CC event and 1 Text event will be added at the same position as the Note On events
	*For every ODD bar number :
	*	1 Pitch Bend event and 1 Poly Pres event will be added at the same position as the Note On events
	*If input file length(bars) is a fractional number :
	*	1 Note On / Note Off pair and 1 Text event will be added to the tick position of that fractional bar length
	*	(Note On and Note Off events are 1 tick away so they don't end up on the same tick)
	*/
	void AddEventsToTestMidiFile(UMidiFile* InMidiFile, int32 InNumTracksExcludingConductorTrack, int32 InNumChannels, float InFileLengthBars)
	{
		constexpr int32 DefaultNoteNumber = 60;//C4
		constexpr int32 DefaultNoteVelocity = 90;
		constexpr uint8 DefaultControllerID = 69; //Hold Pedal
		constexpr uint8 DefaultControlValue = 127;
		constexpr uint8 DefaultPitchBendValueLSB = 64;
		constexpr uint8 DefaultPitchBendValueMSB = 127;
		constexpr uint8 DefaultPolyPressNoteNumber = 62;
		constexpr uint8 DefaultPolyPresValue = 127;

		// these will be useful below...
		const FSongMaps* SongMaps =  InMidiFile->GetSongMaps();
		
		//Add events to track 1 - InNumTracks, Track 0 is the conductor track
		for (int32 TrackIndex = 1; TrackIndex < (InNumTracksExcludingConductorTrack + 1); ++TrackIndex)
		{
			FMidiTrack* CurrentTrack = InMidiFile->GetTrack(TrackIndex);
			for (int32 Channel = 0; Channel < InNumChannels; ++Channel)
			{
				for (int32 Bar = 0; Bar < FMath::CeilToInt32(InFileLengthBars); ++Bar)
				{
					int32 DestinationTick = SongMaps->BarBeatTickToTick(Bar, 1, 0);
					int32 Duration = SongMaps->SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::Beat, DestinationTick) - 1;
					AddNoteOnNoteOffPairToFile(InMidiFile, DefaultNoteNumber, DefaultNoteVelocity, TrackIndex, Channel, DestinationTick, Duration);

					//Currently, Midi CC events & Midi Text events are added to bars with EVEN bar numbers,
					//Midi Poly Press & Pitch Bend event are added to bars with ODD bar numbers
					if (Bar % 2 == 0)
					{
						//Add Control Events to each channels/tracks
						AddCCEventToFile(InMidiFile, DefaultControllerID, DefaultNoteNumber, TrackIndex, Channel, DestinationTick);
						//Add Text events to tracks
						AddTextEventToFile(InMidiFile, TEXT("TextInMidiFile"), TrackIndex, DestinationTick);
					}
					else
					{
						//Add pitch bend events to channels/tracks
						AddPitchEventToFile(InMidiFile, DefaultPitchBendValueLSB, DefaultPitchBendValueMSB, TrackIndex, Channel, DestinationTick);
						//Add Poly Pres events to channels/tracks
						AddPolyPresEventToFile(InMidiFile, DefaultPolyPressNoteNumber, DefaultPolyPresValue, TrackIndex, Channel, DestinationTick);
					}
				}
				//if bar length is a fractional number, add additional midi events after the last integer bar
				if (InFileLengthBars != (int32)InFileLengthBars)
				{
					int32 DestinationTick = SongMaps->BarToTick(InFileLengthBars) - 1;
					int32 Duration = SongMaps->SubdivisionToMidiTicks(EMidiClockSubdivisionQuantization::Beat, DestinationTick) - 1;
					int32 NoteDestinationTick = DestinationTick - (Duration + 1);

					//This will end up getting removed
					AddNoteOnNoteOffPairToFile(InMidiFile, DefaultNoteNumber, DefaultNoteVelocity, TrackIndex, Channel, NoteDestinationTick, Duration);
					//Add 2 CC Events (same controller ID) to test the conform function where it should remove events with the same type on the last tick
					AddCCEventToFile(InMidiFile, DefaultControllerID, DefaultControlValue, TrackIndex, Channel, DestinationTick);
					AddCCEventToFile(InMidiFile, DefaultControllerID, DefaultControlValue + 1, TrackIndex, Channel, DestinationTick);

					//Add 2 Pitch Bend Events to test the conform function where it should remove events with the same type on the last tick
					AddPitchEventToFile(InMidiFile, DefaultPitchBendValueLSB, DefaultPitchBendValueMSB, TrackIndex, Channel, DestinationTick);
					AddPitchEventToFile(InMidiFile, DefaultPitchBendValueLSB + 1, DefaultPitchBendValueMSB + 1, TrackIndex, Channel, DestinationTick);

					//Add 2 Pitch Bend Events to test the conform function where it should remove events with the same type on the last tick
					AddPolyPresEventToFile(InMidiFile, DefaultPolyPressNoteNumber, DefaultPolyPresValue, TrackIndex, Channel, DestinationTick);
					AddPolyPresEventToFile(InMidiFile, DefaultPolyPressNoteNumber, DefaultPolyPresValue + 1, TrackIndex, Channel, DestinationTick);
				}
			}
			InMidiFile->GetTrack(TrackIndex)->Sort();
		}

		//update file information in SongLengthData
		InMidiFile->ScanTracksForSongLengthChange();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestMidiFileImportExport,
		"Harmonix.Midi.MidiFile.ImportExport",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTestMidiFileImportExport,
		"Harmonix.Midi.MidiFile.ImportExport",
		"[MustPass]")
		bool FTestMidiFileImportExport::RunTest(const FString&)
	{
		//input test values for creating a midi file
		const float FileLengthBars = 5.5f;
		const int32 NumChannels = 2;
		const int32 NumTracksIncludingConductorTrack = 4;
		const int32 NumTracksExcludingConductorTrack = NumTracksIncludingConductorTrack - 1;
		const int32 TimeSigNum6 = 6;
		const int32 TimeSigDenum8 = 8;
		const int32 TimeSigNum4 = 4;
		const int32 TimeSigDenum4 = 4;
		const int32 Tempo = 120;
		
		//create an empty midi file to test for rounding to nearest (down)
		UMidiFile* GeneratedMidiFile = CreateAndInitializaMidiFile(FileLengthBars, NumTracksIncludingConductorTrack, TimeSigNum4, TimeSigDenum4, Tempo, true);
		//Add some events to the midi file for testing 
		AddEventsToTestMidiFile(GeneratedMidiFile, NumTracksExcludingConductorTrack, NumChannels, FileLengthBars);

		TArray<uint8> StdMidiFileBytes;
		TSharedPtr<FMemoryWriter> StdMidiFileOut = MakeShared<FMemoryWriter>(StdMidiFileBytes, true);
		GeneratedMidiFile->SaveStdMidiFile(StdMidiFileOut);

		UMidiFile* ReimportedMidiFile = NewObject<UMidiFile>();
		TSharedPtr<FMemoryReader> StdMidiFileIn = MakeShared<FMemoryReader>(StdMidiFileBytes, true);
		ReimportedMidiFile->LoadStdMidiFile(StdMidiFileIn, TEXT("InMemoryMidiFile"));

		// TODO
		//TestTrue(TEXT("Generated midi file survives export/import cycle."),*GeneratedMidiFile == *ReimportedMidiFile);

		return true;
	}

	#define ADD_EXPECTED_MIDI_ERROR(errmsg) AddExpectedError(errmsg, EAutomationExpectedMessageFlags::Contains, 0)

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTestMidiFileMalformed,
		"Harmonix.Midi.MidiFile.MalformedDataHandling",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FTestMidiFileMalformed,
		"Harmonix.Midi.MidiFile.MalformedDataHandling",
		"[MustPass]")
		bool FTestMidiFileMalformed::RunTest(const FString&)
	{
		//input test values for creating a midi file
		const float FileLengthBars = 5.5f;
		const int32 NumChannels = 2;
		const int32 NumTracksIncludingConductorTrack = 4;
		const int32 NumTracksExcludingConductorTrack = NumTracksIncludingConductorTrack - 1;
		const int32 TimeSigNum6 = 6;
		const int32 TimeSigDenum8 = 8;
		const int32 TimeSigNum4 = 4;
		const int32 TimeSigDenum4 = 4;
		const int32 Tempo = 120;

		//create an empty midi file to test for rounding to nearest (down)
		UMidiFile* GeneratedMidiFile = CreateAndInitializaMidiFile(FileLengthBars, NumTracksIncludingConductorTrack, TimeSigNum4, TimeSigDenum4, Tempo, true);
		//Add some events to the midi file for testing 
		AddEventsToTestMidiFile(GeneratedMidiFile, NumTracksExcludingConductorTrack, NumChannels, FileLengthBars);

		TArray<uint8> StdMidiFileBytes;
		TSharedPtr<FMemoryWriter> StdMidiFileOut = MakeShared<FMemoryWriter>(StdMidiFileBytes, true);
		GeneratedMidiFile->SaveStdMidiFile(StdMidiFileOut);

		// Put errors in the data and check for proper handling!
		UMidiFile* ReimportedMidiFile = NewObject<UMidiFile>();
		TArray<uint8> FutzedMidiFileBytes = StdMidiFileBytes;
		TSharedPtr<FMemoryReader> FutzedMidiFileIn = MakeShared<FMemoryReader>(FutzedMidiFileBytes, true);
		FMemoryWriter FutzedMidiFileOut(FutzedMidiFileBytes, true);
		FutzedMidiFileOut.SetByteSwapping(true);

		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI import failed"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Found invalid MIDI status byte"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Finding events on track passed track data block!"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI file header is corrupt"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Only type 0 or 1 MIDI files are supported"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Format 0 file expected only one track"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI file has no tracks"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI file uses SMPTE time division."));
		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI file Ticks Per Quarter Note is not rational"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI track header for track 0 is corrupt"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI track data length exceeds maximum length!"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI track 0 data length as recorded in the header exceeds the amount of data in the file!"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("MIDI track 0 ... Track data underrun"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("bytes but the track ends first"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Found invalid MIDI status byte"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Unsupported MIDI tempo encountered"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Failed to add tempo to Track"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Time signature 0/1 at 1:1.000 has invalid numerator"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Time signature at 1:1.000 has invalid denominator"));
		ADD_EXPECTED_MIDI_ERROR(TEXT("Cannot parse system event"));

		// Put an error in the header ID...
		{
			FutzedMidiFileBytes[1] = 0xFF;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file header ID appropriately failed."), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the header size...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileBytes[4] = 0xFF;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file header SIZE appropriately failed."), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the Format...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(8);
			int16 BadFormat = 0x7EEF;
			FutzedMidiFileOut << BadFormat;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file format failed."), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the Number of tracks...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(8);
			int16 Format = 0;
			int16 TrackNum = 3; // only one track allowed in format 0 file!
			FutzedMidiFileOut << Format;
			FutzedMidiFileOut << TrackNum;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Wrong number of tracks!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the Number of tracks...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(8);
			int16 Format = 1;
			int16 TrackNum = -1; // negative number of tracks!
			FutzedMidiFileOut << Format;
			FutzedMidiFileOut << TrackNum;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Wrong number of tracks!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the TicksPerQuarter...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(12);
			uint16 TPQ = 0x8000;
			FutzedMidiFileOut << TPQ;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Ticks Per Quarter Note. File is SMPTE!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the TicksPerQuarter...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(12);
			uint16 TPQ = 481;
			FutzedMidiFileOut << TPQ;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Ticks Per Quarter Note. Not evenly divisible by 48!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the Track Header ID...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileBytes[14] = 'Z';
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Track Header ID!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the Track Header Size...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(18);
			int32 TrackDataSize = std::numeric_limits<int32>::max();
			FutzedMidiFileOut << TrackDataSize;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Track Header SIZE!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the Track Header Size...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(18);
			int32 TrackDataSize = StdMidiFileBytes.Num();
			FutzedMidiFileOut << TrackDataSize;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Track Header SIZE!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the Track Header Size...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(18);
			int32 TrackDataSize = 15;
			FutzedMidiFileOut << TrackDataSize;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Track Header SIZE!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the track name length...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileOut.Seek(25);
			uint32 StringLength = 0;
			Midi::VarLenNumber::Write(FutzedMidiFileOut, StringLength);
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad string length (zero)!"), ReimportedMidiFile->IsEmpty());

			for (int i = 1; i < 30; ++i)
			{
				if (i == 9 || i == 13 || i == 16 || i == 24)
				{
					// These lengths result in valid'ish strings and parse-able midi messages to follow, so 
					// don't bother testing...
					continue;
				}

				UE_LOGF(LogMIDITest, Log, "Testing string length %d...", i);
				FutzedMidiFileBytes = StdMidiFileBytes;
				FutzedMidiFileIn->Seek(0);
				FutzedMidiFileOut.Seek(25);
				StringLength = i;
				Midi::VarLenNumber::Write(FutzedMidiFileOut, StringLength);
				ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
				TestTrue(*FString::Format(TEXT("Currupt Midi file: Bad string length {0}!"), {i}), ReimportedMidiFile->IsEmpty());
			}
		}

		// Put an error in the Tempo...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileBytes[39] = 0;
			FutzedMidiFileBytes[40] = 0;
			FutzedMidiFileBytes[41] = 0;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Tempo 0!"), ReimportedMidiFile->IsEmpty());

			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileBytes[39] = 0;
			FutzedMidiFileBytes[40] = 0;
			FutzedMidiFileBytes[41] = 1;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Tempo 1!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an error in the Time Signature...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileBytes[46] = 0;
			FutzedMidiFileBytes[47] = 0;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Time Signature 0!"), ReimportedMidiFile->IsEmpty());

			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileBytes[46] = 127;
			FutzedMidiFileBytes[47] = 127;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: Bad Time Signature 1!"), ReimportedMidiFile->IsEmpty());
		}

		// Put an unknown meta event type. Its length is known, so it is skipped rather than rejected...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileBytes[24] = 0x10;
			UMidiFile* UnknownMetaMidiFile = NewObject<UMidiFile>();
			UMidiFile::ELoadResult UnknownMetaResult = UnknownMetaMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Midi file with an unknown meta event type is skipped, not rejected!"), UnknownMetaResult == UMidiFile::ELoadResult::Success);
		}

		// Put an unsupported system status message...
		{
			FutzedMidiFileBytes = StdMidiFileBytes;
			FutzedMidiFileIn->Seek(0);
			FutzedMidiFileBytes[23] = 0xf3;
			ReimportedMidiFile->LoadStdMidiFile(FutzedMidiFileIn, TEXT("InMemoryMidiFile"), Harmonix::Midi::Constants::GTicksPerQuarterNoteInt, Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8, false);
			TestTrue(TEXT("Currupt Midi file: unsupported system status!"), ReimportedMidiFile->IsEmpty());
		}

		return true;
	}

	constexpr const TCHAR* TestFileName = TEXT("RobustnessTest");

	void AppendBigEndian16(TArray<uint8>& Bytes, uint16 Value)
	{
		Bytes.Add(uint8(Value >> 8));
		Bytes.Add(uint8(Value & 0xFF));
	}

	void AppendBigEndian32(TArray<uint8>& Bytes, uint32 Value)
	{
		AppendBigEndian16(Bytes, uint16(Value >> 16));
		AppendBigEndian16(Bytes, uint16(Value & 0xFFFF));
	}

	void AppendVarLen(TArray<uint8>& Bytes, uint32 Value)
	{
		uint8 Groups[4];
		int32 NumGroups = 0;
		do
		{
			Groups[NumGroups++] = uint8(Value & 0x7F);
			Value >>= 7;
		}
		while (Value != 0 && NumGroups < 4);

		for (int32 GroupIndex = NumGroups - 1; GroupIndex >= 0; --GroupIndex)
		{
			Bytes.Add(Groups[GroupIndex] | (GroupIndex > 0 ? 0x80 : 0x00));
		}
	}

	struct FTrackBytes
	{
		TArray<uint8> Data;

		void AddTempo(uint32 DeltaTicks, uint32 MicrosecondsPerQuarterNote)
		{
			AppendVarLen(Data, DeltaTicks);
			Data.Append({ 0xFF, 0x51, 0x03 });
			Data.Add(uint8(MicrosecondsPerQuarterNote >> 16));
			Data.Add(uint8(MicrosecondsPerQuarterNote >> 8));
			Data.Add(uint8(MicrosecondsPerQuarterNote));
		}

		void AddTimeSignature(uint32 DeltaTicks, uint8 Numerator, uint8 DenominatorExponent)
		{
			AppendVarLen(Data, DeltaTicks);
			Data.Append({ 0xFF, 0x58, 0x04, Numerator, DenominatorExponent, 24, 8 });
		}

		void AddTrackName(uint32 DeltaTicks, const ANSICHAR* Name)
		{
			AppendVarLen(Data, DeltaTicks);
			const int32 NameLength = int32(FCStringAnsi::Strlen(Name));
			Data.Append({ 0xFF, 0x03, uint8(NameLength) });
			Data.Append(reinterpret_cast<const uint8*>(Name), NameLength);
		}

		void AddNote(uint32 DeltaTicks, bool bNoteOn, uint8 Note, uint8 Velocity)
		{
			AppendVarLen(Data, DeltaTicks);
			Data.Append({ uint8(bNoteOn ? 0x90 : 0x80), Note, Velocity });
		}

		void AddEndOfTrack(uint32 DeltaTicks)
		{
			AppendVarLen(Data, DeltaTicks);
			Data.Append({ 0xFF, 0x2F, 0x00 });
		}
	};

	TArray<uint8> MakeStandardMidiFile(uint16 Format, uint16 TicksPerQuarterNote, const TArray<FTrackBytes>& Tracks)
	{
		TArray<uint8> Bytes;
		Bytes.Append({ 'M', 'T', 'h', 'd' });
		AppendBigEndian32(Bytes, 6);
		AppendBigEndian16(Bytes, Format);
		AppendBigEndian16(Bytes, uint16(Tracks.Num()));
		AppendBigEndian16(Bytes, TicksPerQuarterNote);
		for (const FTrackBytes& Track : Tracks)
		{
			Bytes.Append({ 'M', 'T', 'r', 'k' });
			AppendBigEndian32(Bytes, uint32(Track.Data.Num()));
			Bytes.Append(Track.Data);
		}
		return Bytes;
	}

	FTrackBytes MakeNoteTrack()
	{
		FTrackBytes Track;
		Track.AddTrackName(0, "Lead");
		Track.AddNote(0, true, 60, 100);
		Track.AddNote(480, false, 60, 0);
		Track.AddEndOfTrack(960);
		return Track;
	}

	FTrackBytes MakeConductorTrack()
	{
		FTrackBytes Conductor;
		Conductor.AddTimeSignature(0, 4, 2);
		Conductor.AddTempo(0, 500000);
		Conductor.AddEndOfTrack(1440);
		return Conductor;
	}

	TArray<uint8> MakeValidMidiFile(uint16 TicksPerQuarterNote = 480)
	{
		return MakeStandardMidiFile(1, TicksPerQuarterNote, { MakeConductorTrack(), MakeNoteTrack() });
	}

	UMidiFile::ELoadResult LoadBuffer(UMidiFile& File, TArray<uint8>& Bytes)
	{
		constexpr bool bEnsureNotFailed = false;
		return File.LoadStdMidiFile(
			Bytes.GetData(),
			Bytes.Num(),
			TestFileName,
			Harmonix::Midi::Constants::GTicksPerQuarterNoteInt,
			Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8,
			bEnsureNotFailed);
	}

	UMidiFile::ELoadResult LoadTrackBytes(UMidiFile& File, const FTrackBytes& Track)
	{
		TArray<uint8> Bytes = MakeStandardMidiFile(1, 480, { MakeConductorTrack(), Track });
		return LoadBuffer(File, Bytes);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportValidFileLoadsTest,
		"Harmonix.Midi.Import.ValidFileLoads",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportValidFileLoadsTest,
		"Harmonix.Midi.Import.ValidFileLoads",
		"[MustPass]")
	bool FMidiImportValidFileLoadsTest::RunTest(const FString&)
	{
		UMidiFile* File = NewObject<UMidiFile>();
		TArray<uint8> Bytes = MakeValidMidiFile();
		UTEST_TRUE("The hand built file loads", LoadBuffer(*File, Bytes) == UMidiFile::ELoadResult::Success);
		UTEST_EQUAL("Conductor plus one note track", File->GetNumTracks(), 2);
		UTEST_FALSE("The loaded file is not empty", File->IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportFailedLoadKeepsExistingDataTest,
		"Harmonix.Midi.Import.FailedLoadKeepsExistingData",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportFailedLoadKeepsExistingDataTest,
		"Harmonix.Midi.Import.FailedLoadKeepsExistingData",
		"[MustPass]")
	bool FMidiImportFailedLoadKeepsExistingDataTest::RunTest(const FString&)
	{
		UMidiFile* File = NewObject<UMidiFile>();
		TArray<uint8> ValidBytes = MakeValidMidiFile();
		UTEST_TRUE("The first load succeeds", LoadBuffer(*File, ValidBytes) == UMidiFile::ELoadResult::Success);
		const int32 NumTracksBefore = File->GetNumTracks();

		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);
		TArray<uint8> CorruptBytes;
		CorruptBytes.Init(0xFF, 16);
		UTEST_TRUE("The corrupt load fails", LoadBuffer(*File, CorruptBytes) == UMidiFile::ELoadResult::Failed);

		UTEST_EQUAL("A failed load leaves the existing tracks alone", File->GetNumTracks(), NumTracksBefore);
		UTEST_FALSE("A failed load does not empty the existing file", File->IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportFirstTimeSignatureAfterTickZeroTest,
		"Harmonix.Midi.Import.FirstTimeSignatureAfterTickZero",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportFirstTimeSignatureAfterTickZeroTest,
		"Harmonix.Midi.Import.FirstTimeSignatureAfterTickZero",
		"[MustPass]")
	bool FMidiImportFirstTimeSignatureAfterTickZeroTest::RunTest(const FString&)
	{
		FTrackBytes Conductor;
		Conductor.AddTempo(0, 500000);
		Conductor.AddTimeSignature(480, 4, 2);
		Conductor.AddEndOfTrack(960);
		TArray<uint8> Bytes = MakeStandardMidiFile(1, 480, { Conductor, MakeNoteTrack() });

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("A file whose first time signature is after tick 0 loads", LoadBuffer(*File, Bytes) == UMidiFile::ELoadResult::Success);
		UTEST_EQUAL("The file has the conductor and the note track", File->GetNumTracks(), 2);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportEndOfTrackLengthPastTrackEndTest,
		"Harmonix.Midi.Import.EndOfTrackLengthPastTrackEnd",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportEndOfTrackLengthPastTrackEndTest,
		"Harmonix.Midi.Import.EndOfTrackLengthPastTrackEnd",
		"[MustPass]")
	bool FMidiImportEndOfTrackLengthPastTrackEndTest::RunTest(const FString&)
	{
		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);

		FTrackBytes BadFinalTrack = MakeNoteTrack();
		BadFinalTrack.Data.RemoveAt(BadFinalTrack.Data.Num() - 1); // the End of Track length byte
		BadFinalTrack.Data.Add(0x40);                              // declares 64 bytes that are not there
		TArray<uint8> FinalTrackBytes = MakeStandardMidiFile(1, 480, { MakeConductorTrack(), BadFinalTrack });
		UMidiFile* FinalTrackFile = NewObject<UMidiFile>();
		UTEST_TRUE("An End of Track that declares bytes past the final track is rejected", LoadBuffer(*FinalTrackFile, FinalTrackBytes) == UMidiFile::ELoadResult::Failed);

		FTrackBytes BadFirstTrack = MakeConductorTrack();
		BadFirstTrack.Data.RemoveAt(BadFirstTrack.Data.Num() - 1);
		BadFirstTrack.Data.Add(0x40);
		TArray<uint8> FirstTrackBytes = MakeStandardMidiFile(1, 480, { BadFirstTrack, MakeNoteTrack() });
		UMidiFile* FirstTrackFile = NewObject<UMidiFile>();
		UTEST_TRUE("An End of Track that declares bytes past a non-final track is rejected", LoadBuffer(*FirstTrackFile, FirstTrackBytes) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportTimeSignatureBeforeLastPointTest,
		"Harmonix.Midi.Import.TimeSignatureBeforeLastPointIsRejected",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportTimeSignatureBeforeLastPointTest,
		"Harmonix.Midi.Import.TimeSignatureBeforeLastPointIsRejected",
		"[MustPass]")
	bool FMidiImportTimeSignatureBeforeLastPointTest::RunTest(const FString&)
	{
		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);
		constexpr uint32 TicksPerBar = 480 * 4;
		FTrackBytes Conductor;
		Conductor.AddTempo(0, 500000);
		Conductor.AddTimeSignature(5 * TicksPerBar, 3, 2);
		Conductor.AddEndOfTrack(0);
		FTrackBytes SecondTrack;
		SecondTrack.AddTimeSignature(1 * TicksPerBar, 5, 2);
		SecondTrack.AddEndOfTrack(0);
		TArray<uint8> Bytes = MakeStandardMidiFile(1, 480, { Conductor, SecondTrack });

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("A time signature at bar 1 after one at bar 5 is rejected", LoadBuffer(*File, Bytes) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportDifferentTimeSignatureAtBarZeroAfterLateFirstTest,
		"Harmonix.Midi.Import.DifferentTimeSignatureAtTickZeroAfterLateFirstIsRejected",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportDifferentTimeSignatureAtBarZeroAfterLateFirstTest,
		"Harmonix.Midi.Import.DifferentTimeSignatureAtTickZeroAfterLateFirstIsRejected",
		"[MustPass]")
	bool FMidiImportDifferentTimeSignatureAtBarZeroAfterLateFirstTest::RunTest(const FString&)
	{
		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);
		constexpr uint32 TicksPerBar = 480 * 4;
		FTrackBytes Conductor;
		Conductor.AddTempo(0, 500000);
		Conductor.AddTimeSignature(1 * TicksPerBar, 3, 2);
		Conductor.AddEndOfTrack(0);
		FTrackBytes SecondTrack;
		SecondTrack.AddTimeSignature(0, 5, 2);
		SecondTrack.AddEndOfTrack(0);
		TArray<uint8> Bytes = MakeStandardMidiFile(1, 480, { Conductor, SecondTrack });

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("A 5/4 at tick 0 conflicts with the implicit 4/4 left by a late first time signature", LoadBuffer(*File, Bytes) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportMatchingTimeSignatureAtBarZeroAfterLateFirstTest,
		"Harmonix.Midi.Import.FourFourAtTickZeroAfterLateFirstIsAccepted",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportMatchingTimeSignatureAtBarZeroAfterLateFirstTest,
		"Harmonix.Midi.Import.FourFourAtTickZeroAfterLateFirstIsAccepted",
		"[MustPass]")
	bool FMidiImportMatchingTimeSignatureAtBarZeroAfterLateFirstTest::RunTest(const FString&)
	{
		constexpr uint32 TicksPerBar = 480 * 4;
		FTrackBytes Conductor;
		Conductor.AddTempo(0, 500000);
		Conductor.AddTimeSignature(1 * TicksPerBar, 3, 2);
		Conductor.AddEndOfTrack(0);
		FTrackBytes SecondTrack;
		SecondTrack.AddTimeSignature(0, 4, 2);
		SecondTrack.AddEndOfTrack(0);
		TArray<uint8> Bytes = MakeStandardMidiFile(1, 480, { Conductor, SecondTrack });

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("A 4/4 at tick 0 matches the implicit 4/4 and is treated as a duplicate", LoadBuffer(*File, Bytes) == UMidiFile::ELoadResult::Success);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportZeroTicksPerQuarterNoteTest,
		"Harmonix.Midi.Import.ZeroTicksPerQuarterNote",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportZeroTicksPerQuarterNoteTest,
		"Harmonix.Midi.Import.ZeroTicksPerQuarterNote",
		"[MustPass]")
	bool FMidiImportZeroTicksPerQuarterNoteTest::RunTest(const FString&)
	{
		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);
		TArray<uint8> Bytes = MakeValidMidiFile(0);

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("A header with zero ticks per quarter note is rejected", LoadBuffer(*File, Bytes) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportOverlongVarLenTest,
		"Harmonix.Midi.Import.VarLenLongerThanFourBytes",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportOverlongVarLenTest,
		"Harmonix.Midi.Import.VarLenLongerThanFourBytes",
		"[MustPass]")
	bool FMidiImportOverlongVarLenTest::RunTest(const FString&)
	{
		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);
		FTrackBytes Track;
		Track.Data.Append({ 0x81, 0x81, 0x81, 0x81, 0x01 }); // a five byte delta time
		Track.Data.Append({ 0x90, 60, 100 });
		Track.AddEndOfTrack(0);

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("A variable length number of more than four bytes is rejected", LoadTrackBytes(*File, Track) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportPaddedVarLenTest,
		"Harmonix.Midi.Import.VarLenPaddedPastFourBytes",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportPaddedVarLenTest,
		"Harmonix.Midi.Import.VarLenPaddedPastFourBytes",
		"[MustPass]")
	bool FMidiImportPaddedVarLenTest::RunTest(const FString&)
	{
		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);
		FTrackBytes Track;
		Track.Data.Append({ 0x80, 0x80, 0x80, 0x80, 0x01 }); // five bytes whose accumulated value is only 1
		Track.Data.Append({ 0x90, 60, 100 });
		Track.AddEndOfTrack(0);

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("A zero-padded variable length number of more than four bytes is rejected", LoadTrackBytes(*File, Track) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportMaxVarLenIsAcceptedTest,
		"Harmonix.Midi.Import.VarLenAtFourByteMaximum",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportMaxVarLenIsAcceptedTest,
		"Harmonix.Midi.Import.VarLenAtFourByteMaximum",
		"[MustPass]")
	bool FMidiImportMaxVarLenIsAcceptedTest::RunTest(const FString&)
	{
		TArray<uint8> MaxBytes = { 0xFF, 0xFF, 0xFF, 0x7F };
		FMemoryReader MaxReader(MaxBytes);
		const TOptional<int32> MaxValue = Midi::VarLenNumber::Read(MaxReader);
		UTEST_TRUE("The largest four byte number is valid", MaxValue.IsSet());
		UTEST_EQUAL("The largest four byte number reads back", MaxValue.GetValue(), 0x0FFFFFFF);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportTickOverflowTest,
		"Harmonix.Midi.Import.AccumulatedTickOverflow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportTickOverflowTest,
		"Harmonix.Midi.Import.AccumulatedTickOverflow",
		"[MustPass]")
	bool FMidiImportTickOverflowTest::RunTest(const FString&)
	{
		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);
		FTrackBytes Track;
		for (int32 NoteIndex = 0; NoteIndex < 12; ++NoteIndex)
		{
			Track.AddNote(0x0FFFFFFF, NoteIndex % 2 == 0, 60, 100);
		}
		Track.AddEndOfTrack(0);

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("Deltas that add up past the int32 tick range are rejected", LoadTrackBytes(*File, Track) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportMetaLengthMismatchTest,
		"Harmonix.Midi.Import.MetaLengthMismatch",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportMetaLengthMismatchTest,
		"Harmonix.Midi.Import.MetaLengthMismatch",
		"[MustPass]")
	bool FMidiImportMetaLengthMismatchTest::RunTest(const FString&)
	{
		AddExpectedError(TestFileName, EAutomationExpectedErrorFlags::Contains, 0);

		FTrackBytes LongTempo;
		LongTempo.Data.Append({ 0x00, 0xFF, 0x51, 0x04, 0x07, 0xA1, 0x20, 0x00 });
		LongTempo.AddEndOfTrack(0);
		UMidiFile* TempoFile = NewObject<UMidiFile>();
		UTEST_TRUE("A tempo event that declares four bytes is rejected", LoadTrackBytes(*TempoFile, LongTempo) == UMidiFile::ELoadResult::Failed);

		FTrackBytes ShortTimeSignature;
		ShortTimeSignature.Data.Append({ 0x00, 0xFF, 0x58, 0x02, 0x04, 0x02 });
		ShortTimeSignature.AddEndOfTrack(0);
		UMidiFile* TimeSignatureFile = NewObject<UMidiFile>();
		UTEST_TRUE("A time signature event that declares two bytes is rejected", LoadTrackBytes(*TimeSignatureFile, ShortTimeSignature) == UMidiFile::ELoadResult::Failed);

		FTrackBytes PastTheEnd;
		PastTheEnd.Data.Append({ 0x00, 0xFF, 0x01, 0x40, 'a' }); // a text event claiming 64 bytes in a track with one left
		UMidiFile* PastTheEndFile = NewObject<UMidiFile>();
		UTEST_TRUE("A meta event longer than the rest of the track is rejected", LoadTrackBytes(*PastTheEndFile, PastTheEnd) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportUnknownMetaEventIsSkippedTest,
		"Harmonix.Midi.Import.UnknownMetaEventIsSkipped",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportUnknownMetaEventIsSkippedTest,
		"Harmonix.Midi.Import.UnknownMetaEventIsSkipped",
		"[MustPass]")
	bool FMidiImportUnknownMetaEventIsSkippedTest::RunTest(const FString&)
	{
		AddExpectedMessage(TestFileName, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		FTrackBytes Track = MakeNoteTrack();
		Track.Data.Insert({ 0x00, 0xFF, 0x7E, 0x02, 0xAA, 0xBB }, 0);

		UMidiFile* File = NewObject<UMidiFile>();
		UTEST_TRUE("A file with an unknown meta event still loads", LoadTrackBytes(*File, Track) == UMidiFile::ELoadResult::Success);
		UTEST_EQUAL("Both tracks are present", File->GetNumTracks(), 2);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiImportMissingFileTest,
		"Harmonix.Midi.Import.MissingFileIsRejected",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiImportMissingFileTest,
		"Harmonix.Midi.Import.MissingFileIsRejected",
		"[MustPass]")
	bool FMidiImportMissingFileTest::RunTest(const FString&)
	{
		AddExpectedError(TEXT("DoesNotExist.mid"), EAutomationExpectedErrorFlags::Contains, 0);
		UMidiFile* File = NewObject<UMidiFile>();
		constexpr bool bEnsureNotFailed = false;
		UTEST_TRUE("A path that cannot be opened is rejected", File->LoadStdMidiFile(
			TEXT("Z:/NoSuchDirectory/DoesNotExist.mid"),
			Harmonix::Midi::Constants::GTicksPerQuarterNoteInt,
			Harmonix::Midi::Constants::EMidiTextEventEncoding::UTF8,
			bEnsureNotFailed) == UMidiFile::ELoadResult::Failed);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiFileDataDropsDanglingTextEventsTest,
		"Harmonix.Midi.PostSerialize.DropsDanglingTextEvents",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(
		FMidiFileDataDropsDanglingTextEventsTest,
		"Harmonix.Midi.PostSerialize.DropsDanglingTextEvents",
		"[MustPass]")
	bool FMidiFileDataDropsDanglingTextEventsTest::RunTest(const FString&)
	{
		using namespace Harmonix::Midi::Constants;

		FMidiFileData Data;
		Data.Tracks.Emplace("Conductor");
		FMidiTrack& Lead = Data.Tracks.Emplace_GetRef();
		Lead.AddTextEvent(10, TEXT("Fine"), GMeta_Text);
		Lead.AddTextEvent(0, TEXT("Lead"), GMeta_TrackName);
		Lead.AddTextEvent(20, TEXT("Dangling"), GMeta_Text);
		Lead.AddTextEvent(30, TEXT("AlsoDangling"), GMeta_Lyric);
		Lead.GetTextRepository()->SetNum(1);
		const int32 NumEventsBefore = Lead.GetNumEvents();

		AddExpectedMessage(TEXT("Removed 3 text event"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedMessage(TEXT("Empty bar map"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
		TArray<uint8> NoBytes;
		FMemoryReader LoadingArchive(NoBytes);
		Data.PostSerialize(LoadingArchive);

		UTEST_EQUAL("The three dangling text events were dropped", Lead.GetNumEvents(), NumEventsBefore - 3);
		UTEST_EQUAL("Only the valid text event is left", Lead.GetNumEvents(), 1);
		const FMidiMsg& Remaining = Lead.GetEvent(0)->GetMsg();
		const FString* RemainingText = Lead.FindTextForMsg(Remaining);
		UTEST_NOT_NULL("The valid text event still resolves", RemainingText);
		UTEST_EQUAL("The valid text event is untouched", *RemainingText, FString(TEXT("Fine")));
		UTEST_NULL("The dangling track name event is gone", Lead.GetName());
		UTEST_NOT_NULL("The conductor keeps its name", Data.Tracks[0].GetName());

		// The expected Warning above allows exactly one occurrence, so a second pass that removed anything would fail the test.
		Data.PostSerialize(LoadingArchive);
		UTEST_EQUAL("A second pass removes nothing", Lead.GetNumEvents(), 1);
		return true;
	}
}
#endif