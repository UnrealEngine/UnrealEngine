// Copyright Epic Games, Inc. All Rights Reserved.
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
	/** Total seconds from bar 1 beat 1. (negative for count-in and/or pickup bars) */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	float SecondsFromBarOne = 0.0f;

	/** Total seconds from the beginning of the musical content (ie. includes all count-in and pickup bars) */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	float SecondsIncludingCountIn = 0.0f;

	/** Time signature: Numerator is beats per bar, Denominator the note value of a beat (4 means a quarter note). 0/0 when unset. */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	FTimeSignature TimeSignature = FTimeSignature::Zero;

	/** Tempo in Quarter Notes Per Minute (BPM) */
	UPROPERTY(BlueprintReadOnly, Category = "MidiSongPosition")
	float Tempo = 0.0f;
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

	// This version is for use when song maps are unavailable. StartBar can be used if you know the content
	// has, or will have, etc. a pickup or count-in. So for example... 
	// If tempo = 60 bpm, time signature = 4/4, and StartBar = -1 (two bars or count-in, bars -1 and 0), then...
	//     InElapsedMs = 0000.0 --> Seconds = -8, ElapsedBars = 0.00, MusicPosition.Bar = -1, MusicPosition.Beat = 1
	//     InElapsedMs = 1000.0 --> Seconds = -7, ElapsedBars = 0.25, MusicPosition.Bar = -1, MusicPosition.Beat = 2
	//     InElapsedMs = 2000.0 --> Seconds = -6, ElapsedBars = 0.50, MusicPosition.Bar = -1, MusicPosition.Beat = 3
	//     InElapsedMs = 3000.0 --> Seconds = -5, ElapsedBars = 0.75, MusicPosition.Bar = -1, MusicPosition.Beat = 4
	//     InElapsedMs = 4000.0 --> Seconds = -4, ElapsedBars = 1.00, MusicPosition.Bar =  0, MusicPosition.Beat = 1
	//     InElapsedMs = 5000.0 --> Seconds = -3, ElapsedBars = 1.25, MusicPosition.Bar =  0, MusicPosition.Beat = 2
	//     InElapsedMs = 6000.0 --> Seconds = -2, ElapsedBars = 1.50, MusicPosition.Bar =  0, MusicPosition.Beat = 3
	//     InElapsedMs = 7000.0 --> Seconds = -1, ElapsedBars = 1.75, MusicPosition.Bar =  0, MusicPosition.Beat = 4
	//     InElapsedMs = 8000.0 --> Seconds =  0, ElapsedBars = 2.00, MusicPosition.Bar =  1, MusicPosition.Beat = 1
	// etc.
	UE_API void SetByTime(float InElapsedMs, float Bpm, const FTimeSignature& InTimeSignature = {}, int32 StartBar = 1);

	UE_API void SetByTime(float InElapsedMs, const ISongMapEvaluator& Map);

	// Low-level version for midi players / parsers that use the low-level
	// "midi tick system" for advancing song position.
	UE_API void SetByTick(float Tick, const ISongMapEvaluator& Map);

	UE_API void Reset();

	/** Tempo converted from Quarter Notes to our Beats, only valid if the time signature is set. */
	UE_API float GetBeatsPerMinute() const;

	float GetBeatsPerSecond() const { return GetBeatsPerMinute() / 60.0f; }

	/** 0 when the time signature has no numerator. */
	float GetBarsPerSecond() const { return TimeSignature.Numerator > 0 ? GetBeatsPerSecond() / TimeSignature.Numerator : 0.0f; }

	// In beats, from 0 up to 1.
	float GetDistanceFromCurrentBeat() const { return FMath::Frac(BeatsIncludingCountIn); }
	float GetDistanceToNextBeat() const { return 1.0f - GetDistanceFromCurrentBeat(); }
	float GetDistanceToClosestBeat() const { return FMath::Min(GetDistanceFromCurrentBeat(), GetDistanceToNextBeat()); }

	// In bars, from 0 up to 1.
	float GetDistanceFromCurrentBar() const { return FMath::Frac(BarsIncludingCountIn); }
	float GetDistanceToNextBar() const { return 1.0f - GetDistanceFromCurrentBar(); }
	float GetDistanceToClosestBar() const { return FMath::Min(GetDistanceFromCurrentBar(), GetDistanceToNextBar()); }

	// What a missing position reads as: a default FMidiSongPos.
	static const FMidiSongPos NoSongPos;

	// operators
	UE_API bool operator<(const FMidiSongPos& rhs) const;
	UE_API bool operator<=(const FMidiSongPos& rhs) const;
	UE_API bool operator>(const FMidiSongPos& rhs) const;
	UE_API bool operator>=(const FMidiSongPos& rhs) const;
	UE_API bool operator==(const FMidiSongPos& rhs) const;

	static UE_API FMidiSongPos Lerp(const FMidiSongPos& A, const FMidiSongPos& B, float Alpha);

	UE_API void SetByTimeAndTick(float Ms, float Tick, const ISongMapEvaluator& Map);
};

inline const FMidiSongPos FMidiSongPos::NoSongPos;

#undef UE_API
