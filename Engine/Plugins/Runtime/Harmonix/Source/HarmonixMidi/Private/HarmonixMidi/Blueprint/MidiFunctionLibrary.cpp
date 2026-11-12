// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMidi/Blueprint/MidiFunctionLibrary.h"

#include "HarmonixMidi/MidiConstants.h"
#include "HarmonixMidi/MidiSongPos.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MidiFunctionLibrary)

FMidiNote UMidiNoteFunctionLibrary::GetMinMidiNote()
{
	return FMidiNote(Harmonix::Midi::Constants::GMinNote);
}

FMidiNote UMidiNoteFunctionLibrary::GetMaxMidiNote()
{
	return FMidiNote(Harmonix::Midi::Constants::GMaxNote);
}

uint8 UMidiNoteFunctionLibrary::GetMinNoteNumber()
{
	return Harmonix::Midi::Constants::GMinNote;
}

uint8 UMidiNoteFunctionLibrary::GetMaxNoteNumber()
{
	return Harmonix::Midi::Constants::GMaxNote;
}

int UMidiNoteFunctionLibrary::GetMaxNumNotes()
{
	return Harmonix::Midi::Constants::GMaxNumNotes;
}

uint8 UMidiNoteFunctionLibrary::GetMinNoteVelocity()
{
	return Harmonix::Midi::Constants::GMinVelocity;
}

uint8 UMidiNoteFunctionLibrary::GetMaxNoteVelocity()
{
	return Harmonix::Midi::Constants::GMaxVelocity;
}

float UMusicalTickFunctionLibrary::GetTicksPerQuarterNote()
{
	return Harmonix::Midi::Constants::GTicksPerQuarterNote;
}

int32 UMusicalTickFunctionLibrary::GetTicksPerQuarterNoteInt()
{
	return Harmonix::Midi::Constants::GTicksPerQuarterNoteInt;
}

float UMusicalTickFunctionLibrary::GetQuarterNotesPerTick()
{
	return Harmonix::Midi::Constants::GQuarterNotesPerTick;
}

float UMusicalTickFunctionLibrary::TickToQuarterNote(float InTick)
{
	return InTick * Harmonix::Midi::Constants::GQuarterNotesPerTick;
}

float UMusicalTickFunctionLibrary::QuarterNoteToTick(float InQuarterNote)
{
	return InQuarterNote * Harmonix::Midi::Constants::GTicksPerQuarterNote;
}

FMidiSongPos UMidiSongPosFunctionLibrary::LerpSongPos(const FMidiSongPos& A, const FMidiSongPos& B, float Alpha)
{
	return FMidiSongPos::Lerp(A, B, Alpha);
}

FMidiSongPos UMidiSongPosFunctionLibrary::MakeSongPosFromTime(float TimeMs, float BeatsPerMinute, const FTimeSignature& TimeSignature, int32 StartBar /*= 1*/)
{
	FMidiSongPos Result;
	Result.SetByTime(TimeMs, BeatsPerMinute, TimeSignature, StartBar);
	return Result;
}

float UMidiSongPosFunctionLibrary::GetDistanceFromCurrentBeat(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceFromCurrentBeat();
}

float UMidiSongPosFunctionLibrary::GetDistanceToNextBeat(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceToNextBeat();
}

float UMidiSongPosFunctionLibrary::GetDistanceToClosestBeat(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceToClosestBeat();
}

float UMidiSongPosFunctionLibrary::GetDistanceFromCurrentBar(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceFromCurrentBar();
}

float UMidiSongPosFunctionLibrary::GetDistanceToNextBar(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceToNextBar();
}

float UMidiSongPosFunctionLibrary::GetDistanceToClosestBar(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceToClosestBar();
}

bool UTimeSignatureFunctionLibrary::EqualEqual_TimeSignature(const FTimeSignature& A, const FTimeSignature& B)
{
	return A == B;
}

bool UTimeSignatureFunctionLibrary::NotEqual_TimeSignature(const FTimeSignature& A, const FTimeSignature& B)
{
	return A != B;
}
