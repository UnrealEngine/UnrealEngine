// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HarmonixMidi/Blueprint/MidiNote.h"
#include "HarmonixMidi/MidiSongPos.h"

#include "Kismet/BlueprintFunctionLibrary.h"

#include "MidiFunctionLibrary.generated.h"

#define UE_API HARMONIXMIDI_API

struct FMidiSongPos;

/**
* Function library for FMidiNote and various midi note constants
*/
UCLASS(MinimalAPI)
class UMidiNoteFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintPure, Meta = (DisplayName = "FMidiNote To int64", CompactNodeTitle = "->", BlueprintAutocast), Category = "Midi")
	static int MidiNoteToInt(const FMidiNote& InMidiNote) { return InMidiNote.NoteNumber; }

	UFUNCTION(BlueprintPure, Meta = (DisplayName = "int64 to FMidiNote", CompactNodeTitle = "->", BlueprintAutocast), Category = "Midi")
	static FMidiNote IntToMidiNote(int InInt) { return FMidiNote(InInt); }

	UFUNCTION(BlueprintPure, Meta = (DisplayName = "FMidiNote To byte", CompactNodeTitle = "->", BlueprintAutocast), Category = "Midi")
	static uint8 MidiNoteToByte(const FMidiNote& InMidiNote) { return InMidiNote.NoteNumber; }

	UFUNCTION(BlueprintPure, Meta = (DisplayName = "byte to FMidiNote", CompactNodeTitle = "->", BlueprintAutocast), Category = "Midi")
	static FMidiNote ByteToMidiNote(uint8 InByte) { return FMidiNote(InByte); }

	UFUNCTION(BlueprintPure, Category = "Midi")
	static FMidiNote MakeLiteralMidiNote(FMidiNote Value) { return Value; }

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API FMidiNote GetMinMidiNote();

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API FMidiNote GetMaxMidiNote();

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API uint8 GetMinNoteNumber();

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API uint8 GetMaxNoteNumber();

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API int GetMaxNumNotes();

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API uint8 GetMinNoteVelocity();

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API uint8 GetMaxNoteVelocity();
};

/**
* Function library for converting Ticks to Beats and Beats to Ticks and other midi constants
*/
UCLASS(MinimalAPI)
class UMusicalTickFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetTicksPerQuarterNote();

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API int GetTicksPerQuarterNoteInt();
	 
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetQuarterNotesPerTick();

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float TickToQuarterNote(float InTick);

	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float QuarterNoteToTick(float InQuarterNote);
};

/**
* Function library for FMidiSongPos
*/
UCLASS(MinimalAPI)
class UMidiSongPosFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Midi", meta = (DisplayName = "Lerp (MIDI Song Position)"))
	static UE_API FMidiSongPos LerpSongPos(const FMidiSongPos& A, const FMidiSongPos& B, float Alpha);

	/** TimeMs counts from the start of the count-in, not from bar 1. */
	UFUNCTION(BlueprintPure, Category="Midi", meta=(NativeMakeFunc, DisplayName = "Make MIDI Song Position from Ms", AutoCreateRefTerm = "TimeSignature"))
	static UE_API FMidiSongPos MakeSongPosFromMs(float TimeMs, float BeatsPerMinute, const FTimeSignature& TimeSignature, int32 StartBar = 1);

	/** How far the position is past the start of its beat, in beats from 0 up to but not including 1. 0.25 is a quarter of the way into the beat. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetDistanceFromLastBeat(const FMidiSongPos& SongPos);

	/** How far the position is from the start of the next beat, in beats from 0 up to but not including 1. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetDistanceToNextBeat(const FMidiSongPos& SongPos);

	/** How far the position is from the nearest beat start, before or after it, in beats from 0 to 0.5, inclusive. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetDistanceToClosestBeat(const FMidiSongPos& SongPos);

	/** How far the position is past the start of its bar, in bars from 0 up to but not including 1. 0.5 is halfway through the bar. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetDistanceFromLastBar(const FMidiSongPos& SongPos);

	/** How far the position is from the start of the next bar, in bars from 0 up to but not including 1. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetDistanceToNextBar(const FMidiSongPos& SongPos);

	/** How far the position is from the nearest bar start, before or after it, in bars from 0 to 0.5, inclusive. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetDistanceToClosestBar(const FMidiSongPos& SongPos);

	/** Beats per minute at the playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetBeatsPerMinute(const FMidiSongPos& SongPos);

	/** Beats per minute as authored, ignoring playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetAuthoredBeatsPerMinute(const FMidiSongPos& SongPos);

	/** Beats per second at the playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetBeatsPerSecond(const FMidiSongPos& SongPos);

	/** Beats per second as authored, ignoring playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetAuthoredBeatsPerSecond(const FMidiSongPos& SongPos);

	/** Bars per second, 0 without a time signature at the playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetBarsPerSecond(const FMidiSongPos& SongPos);

	/** Bars per second, 0 without a time signature as authored, ignoring playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetAuthoredBarsPerSecond(const FMidiSongPos& SongPos);

	/** Seconds per beat, 0 when the rate is 0 at the playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetSecondsPerBeat(const FMidiSongPos& SongPos);

	/** Seconds per beat, 0 when the rate is 0 as authored, ignoring playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetAuthoredSecondsPerBeat(const FMidiSongPos& SongPos);

	/** Seconds per bar, 0 when the rate is 0 at the playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetSecondsPerBar(const FMidiSongPos& SongPos);

	/** Seconds per bar, 0 when the rate is 0 as authored, ignoring playback speed. */
	UFUNCTION(BlueprintPure, Category = "Midi")
	static UE_API float GetAuthoredSecondsPerBar(const FMidiSongPos& SongPos);
};

/**
* Function library for FTimeSignature
*/
UCLASS(MinimalAPI)
class UTimeSignatureFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** True when both the numerator and the denominator match. */
	UFUNCTION(BlueprintPure, Category = "Midi", meta = (DisplayName = "Equal (Time Signature)", CompactNodeTitle = "==", ScriptMethod = "Equals", ScriptOperator = "==", Keywords = "== equal"))
	static UE_API bool EqualEqual_TimeSignature(const FTimeSignature& A, const FTimeSignature& B);

	/** True when the numerator or the denominator differs. */
	UFUNCTION(BlueprintPure, Category = "Midi", meta = (DisplayName = "Not Equal (Time Signature)", CompactNodeTitle = "!=", ScriptMethod = "NotEqual", ScriptOperator = "!=", Keywords = "!= not equal"))
	static UE_API bool NotEqual_TimeSignature(const FTimeSignature& A, const FTimeSignature& B);
};

#undef UE_API
