// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "HarmonixMidi/BarMap.h"
#include "HarmonixMidi/BeatMap.h"
#include "HarmonixMidi/MidiConstants.h"
#include "Math/UnrealMathUtility.h"
#include "SectionMap.h"

#include "MidiSongPos.generated.h"

#define UE_API HARMONIXMIDI_API

struct ISongMapEvaluator;

/////////////////////////////////////////////////////////////////////////////
 // Position within a song (midi info)
//
USTRUCT(BlueprintType, Meta = (DisplayName = "MIDI Song Position"))
struct FMidiSongPos
{
	GENERATED_BODY()

public:
	/** Total seconds from bar 1 beat 1. (negative for count-in and/or pickup bars)
	 * Do NOT pass this into SongMaps.  SongMaps only take times/ticks/bars including countin. */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	float SecondsFromBarOne = 0.0f;

	/** Total seconds from the beginning of the musical content (ie. includes all count-in and pickup bars) */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	float SecondsIncludingCountIn = 0.0f;

	/** Time signature: Numerator is beats per bar, Denominator the note value of a beat (4 means a quarter note). 0/0 when unset. */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	FTimeSignature TimeSignature = FTimeSignature::Zero;

	/**
	 * Authored tempo in quarter notes per minute, ignoring playback speed.
	 * Not beats per minute unless the beat is a quarter note. Almost always use Get Beats Per Minute instead.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	float AuthoredTempo = 0.0f;

	/** Total bars from the beginning of the song. */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	float BarsIncludingCountIn = 0.0f;

	/** Total beats from the beginning of the song. */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	float BeatsIncludingCountIn = 0.0f;

	/**
	 * Whether this beat is a Downbeat (beat 1 of the current bar) or otherwise
	 * This value is determined by the authored content
	 * Defaults to "Normal"
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	EMusicalBeatType BeatType = EMusicalBeatType::Normal;

	/** The Musical Timestamp: Bar Number and Beat Number within the bar (Bar 1 Beat 1.0f) */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	FMusicTimestamp Timestamp;

	/** The song section this position is in, from the MIDI section markers. */
	UPROPERTY(BlueprintReadOnly, NotReplicated, Category = "MidiSongPosition")
	FSongSection CurrentSongSection;

	/** Current playback speed. 1 when playing at the authored tempo, 0.5 at half speed. */
	UPROPERTY(BlueprintReadOnly, NotReplicated, Category = "MidiSongPosition")
	float Speed = 1.0f;

	// This version is for use when song maps are unavailable. StartBar can be used if you know the content
	// has, or will have, etc. a pickup or count-in. So for example... 
	// If tempo = 60 bpm, time signature = 4/4, and StartBar = -1 (two bars or count-in, bars -1 and 0), then...
	//     InMsIncludingCountIn = 0000.0 --> Seconds = -8, ElapsedBars = 0.00, MusicPosition.Bar = -1, MusicPosition.Beat = 1
	//     InMsIncludingCountIn = 1000.0 --> Seconds = -7, ElapsedBars = 0.25, MusicPosition.Bar = -1, MusicPosition.Beat = 2
	//     InMsIncludingCountIn = 2000.0 --> Seconds = -6, ElapsedBars = 0.50, MusicPosition.Bar = -1, MusicPosition.Beat = 3
	//     InMsIncludingCountIn = 3000.0 --> Seconds = -5, ElapsedBars = 0.75, MusicPosition.Bar = -1, MusicPosition.Beat = 4
	//     InMsIncludingCountIn = 4000.0 --> Seconds = -4, ElapsedBars = 1.00, MusicPosition.Bar =  0, MusicPosition.Beat = 1
	//     InMsIncludingCountIn = 5000.0 --> Seconds = -3, ElapsedBars = 1.25, MusicPosition.Bar =  0, MusicPosition.Beat = 2
	//     InMsIncludingCountIn = 6000.0 --> Seconds = -2, ElapsedBars = 1.50, MusicPosition.Bar =  0, MusicPosition.Beat = 3
	//     InMsIncludingCountIn = 7000.0 --> Seconds = -1, ElapsedBars = 1.75, MusicPosition.Bar =  0, MusicPosition.Beat = 4
	//     InMsIncludingCountIn = 8000.0 --> Seconds =  0, ElapsedBars = 2.00, MusicPosition.Bar =  1, MusicPosition.Beat = 1
	// etc.
	UE_API void SetByMs(float InMsIncludingCountIn, float Bpm, const FTimeSignature& InTimeSignature = {}, int32 StartBar = 1);

	UE_API void SetByMs(float InMsIncludingCountIn, const ISongMapEvaluator& Map, float InSpeed = 1.0f);

	// Low-level version for midi players / parsers that use the low-level
	// "midi tick system" for advancing song position.
	UE_API void SetByTick(float Tick, const ISongMapEvaluator& Map, float InSpeed = 1.0f);

	UE_API void Reset();

	// The plain rates are the playback rates, scaled by Speed. The authored rates ignore playback speed.
	// The seconds-per getters return 0, not infinity, when the rate is 0.

	/**
	 * AuthoredTempo converted from Quarter Notes to our Beats, only valid if the time signature is set.
	 * Authored, so it doesn't change with playback speed.
	 */
	UE_API float GetAuthoredBeatsPerMinute() const;
	/** The beats per minute playing right now. While paused, it still reports the rate playback resumes at. */
	float GetBeatsPerMinute() const { return GetAuthoredBeatsPerMinute() * Speed; }

	/** Quarter notes per minute at the playback speed. */
	float GetTempo() const { return AuthoredTempo * Speed; }

	float GetAuthoredBeatsPerSecond() const { return GetAuthoredBeatsPerMinute() / 60.0f; }
	float GetBeatsPerSecond() const { return GetAuthoredBeatsPerSecond() * Speed; }

	/** 0 when the time signature has no numerator. */
	float GetAuthoredBarsPerSecond() const { return TimeSignature.Numerator > 0 ? GetAuthoredBeatsPerSecond() / TimeSignature.Numerator : 0.0f; }
	float GetBarsPerSecond() const { return GetAuthoredBarsPerSecond() * Speed; }

	float GetAuthoredSecondsPerBeat() const { return Reciprocal(GetAuthoredBeatsPerSecond()); }
	float GetSecondsPerBeat() const { return Reciprocal(GetBeatsPerSecond()); }

	float GetAuthoredSecondsPerBar() const { return Reciprocal(GetAuthoredBarsPerSecond()); }
	float GetSecondsPerBar() const { return Reciprocal(GetBarsPerSecond()); }

	// In beats, from 0 up to but not including 1.
	float GetDistanceFromLastBeat() const { return FMath::Frac(BeatsIncludingCountIn); }
	float GetDistanceToNextBeat() const { return FMath::Frac(-BeatsIncludingCountIn); }
	// In beats, from 0 to .5, inclusive.
	float GetDistanceToClosestBeat() const { return FMath::Min(GetDistanceFromLastBeat(), GetDistanceToNextBeat()); }

	// In bars, from 0 to but not including 1.
	float GetDistanceFromLastBar() const { return FMath::Frac(BarsIncludingCountIn); }
	float GetDistanceToNextBar() const { return FMath::Frac(-BarsIncludingCountIn); }
	// In bars, from 0 to .5, inclusive.
	float GetDistanceToClosestBar() const { return FMath::Min(GetDistanceFromLastBar(), GetDistanceToNextBar()); }

	// What a missing position reads as: a default FMidiSongPos.
	static const FMidiSongPos NoSongPos;

	// operators
	UE_API bool operator<(const FMidiSongPos& rhs) const;
	UE_API bool operator<=(const FMidiSongPos& rhs) const;
	UE_API bool operator>(const FMidiSongPos& rhs) const;
	UE_API bool operator>=(const FMidiSongPos& rhs) const;
	UE_API bool operator==(const FMidiSongPos& rhs) const;

	static UE_API FMidiSongPos Lerp(const FMidiSongPos& A, const FMidiSongPos& B, float Alpha);

	UE_API void SetByMsAndTick(float InMsIncludingCountIn, float InTick, const ISongMapEvaluator& Map, float InSpeed = 1.0f);

	UE_DEPRECATED(6.0, "Use SetByMs.")
	void SetByTime(float InMsIncludingCountIn, float Bpm, const FTimeSignature& InTimeSignature = {}, int32 StartBar = 1) { SetByMs(InMsIncludingCountIn, Bpm, InTimeSignature, StartBar); }

	UE_DEPRECATED(6.0, "Use SetByMs.")
	void SetByTime(float InMsIncludingCountIn, const ISongMapEvaluator& Map, float InSpeed = 1.0f) { SetByMs(InMsIncludingCountIn, Map, InSpeed); }

	UE_DEPRECATED(6.0, "Use SetByMsAndTick.")
	void SetByTimeAndTick(float InMsIncludingCountIn, float InTick, const ISongMapEvaluator& Map, float InSpeed = 1.0f) { SetByMsAndTick(InMsIncludingCountIn, InTick, Map, InSpeed); }

private:
	static float Reciprocal(float Rate) { return Rate != 0.0f ? 1.0f / Rate : 0.0f; }
};

inline const FMidiSongPos FMidiSongPos::NoSongPos;

/** A musical moment, such as a beat, bar or section, and the song position it happened at. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMidiSongPosEvent, const FMidiSongPos&, SongPos);

#undef UE_API
