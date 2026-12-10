// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

FMidiSongPos UMidiSongPosFunctionLibrary::MakeSongPosFromMs(float TimeMs, float BeatsPerMinute, const FTimeSignature& TimeSignature, int32 StartBar /*= 1*/)
{
	FMidiSongPos Result;
	Result.SetByMs(TimeMs, BeatsPerMinute, TimeSignature, StartBar);
	return Result;
}

float UMidiSongPosFunctionLibrary::GetDistanceFromLastBeat(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceFromLastBeat();
}

float UMidiSongPosFunctionLibrary::GetDistanceToNextBeat(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceToNextBeat();
}

float UMidiSongPosFunctionLibrary::GetDistanceToClosestBeat(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceToClosestBeat();
}

float UMidiSongPosFunctionLibrary::GetDistanceFromLastBar(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceFromLastBar();
}

float UMidiSongPosFunctionLibrary::GetDistanceToNextBar(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceToNextBar();
}

float UMidiSongPosFunctionLibrary::GetDistanceToClosestBar(const FMidiSongPos& SongPos)
{
	return SongPos.GetDistanceToClosestBar();
}

float UMidiSongPosFunctionLibrary::GetBeatsPerMinute(const FMidiSongPos& SongPos)
{
	return SongPos.GetBeatsPerMinute();
}

float UMidiSongPosFunctionLibrary::GetAuthoredBeatsPerMinute(const FMidiSongPos& SongPos)
{
	return SongPos.GetAuthoredBeatsPerMinute();
}

float UMidiSongPosFunctionLibrary::GetBeatsPerSecond(const FMidiSongPos& SongPos)
{
	return SongPos.GetBeatsPerSecond();
}

float UMidiSongPosFunctionLibrary::GetAuthoredBeatsPerSecond(const FMidiSongPos& SongPos)
{
	return SongPos.GetAuthoredBeatsPerSecond();
}

float UMidiSongPosFunctionLibrary::GetBarsPerSecond(const FMidiSongPos& SongPos)
{
	return SongPos.GetBarsPerSecond();
}

float UMidiSongPosFunctionLibrary::GetAuthoredBarsPerSecond(const FMidiSongPos& SongPos)
{
	return SongPos.GetAuthoredBarsPerSecond();
}

float UMidiSongPosFunctionLibrary::GetSecondsPerBeat(const FMidiSongPos& SongPos)
{
	return SongPos.GetSecondsPerBeat();
}

float UMidiSongPosFunctionLibrary::GetAuthoredSecondsPerBeat(const FMidiSongPos& SongPos)
{
	return SongPos.GetAuthoredSecondsPerBeat();
}

float UMidiSongPosFunctionLibrary::GetSecondsPerBar(const FMidiSongPos& SongPos)
{
	return SongPos.GetSecondsPerBar();
}

float UMidiSongPosFunctionLibrary::GetAuthoredSecondsPerBar(const FMidiSongPos& SongPos)
{
	return SongPos.GetAuthoredSecondsPerBar();
}

bool UTimeSignatureFunctionLibrary::EqualEqual_TimeSignature(const FTimeSignature& A, const FTimeSignature& B)
{
	return A == B;
}

bool UTimeSignatureFunctionLibrary::NotEqual_TimeSignature(const FTimeSignature& A, const FTimeSignature& B)
{
	return A != B;
}
