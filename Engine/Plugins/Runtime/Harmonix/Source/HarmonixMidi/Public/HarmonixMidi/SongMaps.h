// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "HarmonixMidi/TempoMap.h"
#include "HarmonixMidi/BarMap.h"
#include "HarmonixMidi/BeatMap.h"
#include "HarmonixMidi/ChordMap.h"
#include "HarmonixMidi/SectionMap.h"
#include "Misc/MusicalTime.h"
#include "Sound/QuartzQuantizationUtilities.h"
#include "FrameBasedMusicMap.h"
#include <limits>

#include "SongMaps.generated.h"

#define UE_API HARMONIXMIDI_API

class IMidiReader;
class FStdMidiFileReader;
class FSongMapReceiver;
class UMidiFile;
struct FMidiFileData;
struct FMusicTimeInterval;

namespace HarmonixMetasound 
{
	class FMidiClock;
}

UENUM(BlueprintType)
enum class EMidiFileQuantizeDirection : uint8
{
	Nearest = 0,
	Up = 1,
	Down = 2
};

UENUM(BlueprintType)
enum class EMidiClockSubdivisionQuantization : uint8
{
	Bar = static_cast<uint8>(EQuartzCommandQuantization::Bar),
	Beat = static_cast<uint8>(EQuartzCommandQuantization::Beat),
	ThirtySecondNote = static_cast<uint8>(EQuartzCommandQuantization::ThirtySecondNote),
	SixteenthNote = static_cast<uint8>(EQuartzCommandQuantization::SixteenthNote),
	EighthNote = static_cast<uint8>(EQuartzCommandQuantization::EighthNote),
	QuarterNote = static_cast<uint8>(EQuartzCommandQuantization::QuarterNote),
	HalfNote = static_cast<uint8>(EQuartzCommandQuantization::HalfNote),
	WholeNote = static_cast<uint8>(EQuartzCommandQuantization::WholeNote),
	DottedSixteenthNote = static_cast<uint8>(EQuartzCommandQuantization::DottedSixteenthNote),
	DottedEighthNote = static_cast<uint8>(EQuartzCommandQuantization::DottedEighthNote),
	DottedQuarterNote = static_cast<uint8>(EQuartzCommandQuantization::DottedQuarterNote),
	DottedHalfNote = static_cast<uint8>(EQuartzCommandQuantization::DottedHalfNote),
	DottedWholeNote = static_cast<uint8>(EQuartzCommandQuantization::DottedWholeNote),
	SixteenthNoteTriplet = static_cast<uint8>(EQuartzCommandQuantization::SixteenthNoteTriplet),
	EighthNoteTriplet = static_cast<uint8>(EQuartzCommandQuantization::EighthNoteTriplet),
	QuarterNoteTriplet = static_cast<uint8>(EQuartzCommandQuantization::QuarterNoteTriplet),
	HalfNoteTriplet = static_cast<uint8>(EQuartzCommandQuantization::HalfNoteTriplet),
	None = static_cast<uint8>(EQuartzCommandQuantization::None)
};

USTRUCT()
struct FSongLengthData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 LengthTicks = 0;
	UPROPERTY()
	float LengthFractionalBars = 0.0f;
	UPROPERTY()
	int32 LastTick = 0;

	bool operator==(const FSongLengthData& Other) const
	{
		return	LengthTicks == Other.LengthTicks &&
				LengthFractionalBars == Other.LengthFractionalBars && 
				LastTick == Other.LastTick;
	}
};

/**
 * Read-only access to a song's tempo, beat, bar, section and chord maps.
 * It converts between ms, ticks, beats, bars and timestamps, and looks up what the maps hold at a position.
 * FSongMaps owns its maps, FMidiFileData exposes its song maps, and FSongMapsWithAlternateTempoSource
 * takes the tempo map from one evaluator and the rest from another.
 *
 * XToY converts to a type that converts fully back. Integer ticks count as fully convertible.
 * Get...At... looks up data stored at a position, or converts in a way that loses information, such as to an integer index.
 */
struct ISongMapEvaluator
{
public:
	virtual ~ISongMapEvaluator() = default;

	UE_API int32 GetTicksPerQuarterNote() const;
	UE_API float TickToMs(float Tick) const;
	float TickToSeconds(float Tick) const { return TickToMs(Tick) / 1000.0f; }
	UE_API float MsToTick(float Ms) const;
	float SecondsToTick(float Seconds) const { return MsToTick(Seconds * 1000.0f); }
	UE_API float GetCountInSeconds() const;

	// tempo
	UE_API const FTempoInfoPoint* GetTempoInfoAtMs(float Ms) const; // Null if empty or before the first point
	UE_API const FTempoInfoPoint* GetTempoInfoAtTick(int32 Tick) const; // Null if empty or before the first point
	UE_API int32 GetTempoPointIndexAtTick(int32 Tick) const; // INDEX_NONE if empty or before the first point
	UE_API const FTempoInfoPoint* GetTempoInfoPoint(int32 PointIndex) const; // Null if the index is invalid
	UE_API int32 GetNumTempoChanges() const;
	UE_API float GetTempoAtMs(float Ms) const;
	UE_API float GetTempoAtTick(int32 Tick) const;
	UE_API bool TempoMapIsEmpty() const;

	// beats
	UE_API float BeatToMs(float Beat) const; // Beat is zero indexed, includes count-in.
	UE_API float BeatToTick(float Beat) const; // Beat is zero indexed, includes count-in.
	UE_API float GetMsPerBeatAtMs(float Ms) const;
	UE_API float GetMsPerBeatAtTick(int32 Tick) const;
	UE_API float MsToBeat(float Ms) const; // Beat is zero indexed, includes count-in.
	UE_API float TickToBeat(float Tick) const; // Beat is zero indexed, includes count-in.
	UE_API int32 GetBeatIndexAtMs(float Ms) const;
	UE_API int32 GetBeatIndexAtTick(int32 Tick) const;
	UE_API EMusicalBeatType GetBeatTypeAtMs(float Ms) const;
	UE_API EMusicalBeatType GetBeatTypeAtTick(int32 Tick) const;
	UE_API const FBeatMapPoint* GetBeatPointInfoAtMs(float Ms, int32* PointIndex = nullptr) const;
	UE_API const FBeatMapPoint* GetBeatPointInfoAtTick(int32 Tick, int32* PointIndex = nullptr) const;

	// With a beat map, a bar runs from one downbeat to the next rather than following the time signature.
	UE_API float GetBeatInBarAtMs(float Ms) const; // One indexed fractional beat in the bar, or 0 without a beat map or bar map.
	UE_API float GetBeatInBarAtTick(float Tick) const; // One indexed fractional beat in the bar, or 0 without a beat map or bar map.
	UE_API int32 GetNumBeatsInBarAtMs(float Ms) const; // Beats in the bar, or 0 without a beat map or bar map.
	UE_API int32 GetNumBeatsInBarAtTick(int32 Tick) const; // Beats in the bar, or 0 without a beat map or bar map.
	UE_API bool BeatMapIsEmpty() const;

	// bars
	UE_API int32 GetStartBar() const;
	UE_API int32 GetNumTimeSignatureChanges() const;
	UE_API const FTimeSignature* GetTimeSignatureAtMs(float Ms) const;
	UE_API const FTimeSignature* GetTimeSignatureAtTick(int32 Tick) const;
	UE_API int32 GetTimeSignaturePointIndexAtTick(int32 Tick) const; // INDEX_NONE if empty or before the first point
	UE_API const FTimeSignature* GetTimeSignatureAtMusicTimestampBar(int32 BarNumber) const; // BarNumber is one indexed, excludes count-in.
	UE_API const FTimeSignaturePoint& GetTimeSignaturePointAtTick(float Tick) const; // 4/4 if empty
	UE_API const FTimeSignaturePoint& GetTimeSignaturePoint(int32 PointIndex) const; // Point 0 if invalid, 4/4 if empty
	UE_API float MsToBar(float Ms) const; // Bar is zero indexed, includes count-in.
	UE_API float BarToMs(float Bar) const; // Bar is zero indexed, includes count-in.
	UE_API float GetMsPerBarAtMs(float Ms) const;
	UE_API float GetMsPerBarAtTick(float Tick) const;
	UE_API bool BarMapIsEmpty() const;
	UE_API FMusicTimestamp TickToMusicTimestamp(float Tick, int32* OutBeatsPerBar = nullptr) const;
	UE_API int32 BarIndexToTick(int32 BarIndex, int32* OutBeatsPerBar = nullptr, int32* OutTicksPerBeat = nullptr) const; // BarIndex is zero indexed, includes count-in.
	UE_API int32 BarBeatTickToTick(int32 BarIndex, int32 BeatInBar, int32 TickInBeat) const; // BarIndex is zero indexed, includes count-in. BeatInBar is one indexed.
	UE_API float BarToTick(float Bar) const; // Bar is zero indexed, includes count-in.
	UE_API int32 GetBarIndexAtTick(int32 Tick) const; // Bar index is zero indexed, includes count-in.
	UE_API float TickToBar(float Tick) const; // Bar is zero indexed, includes count-in.
	UE_API void TickToBarBeatTick(int32 RawTick, int32& OutBarIndex, int32& OutBeatInBar, int32& OutTickIndexInBeat, int32* OutBeatsPerBar = nullptr, int32* OutTicksPerBeat = nullptr) const; // OutBarIndex is zero indexed, includes count-in. OutBeatInBar is one indexed.
	UE_API int32 MusicTimestampToQuantizedTick(const FMusicTimestamp& Timestamp, const EMidiClockSubdivisionQuantization Quantize) const;
	UE_API int32 SubdivisionToMidiTicks(const EMidiClockSubdivisionQuantization Division, const int32 AtTick) const;
	/** Moves Timestamp by the interval, earlier for a negative multiplier. */
	UE_API FMusicTimestamp IncrementTimestampByInterval(const FMusicTimestamp& Timestamp, const FMusicTimeInterval& Interval) const;
	/** Moves Timestamp by the interval's offset, less any whole intervals in it. */
	UE_API FMusicTimestamp IncrementTimestampByOffset(const FMusicTimestamp& Timestamp, const FMusicTimeInterval& Interval) const;
	UE_API float MusicTimestampToTick(const FMusicTimestamp& Timestamp) const;
	UE_API int32 MusicTimestampBarToTick(int32 BarNumber, int32* OutBeatsPerBar = nullptr, int32* OutTicksPerBeat = nullptr) const;

	// sections
	UE_API const TArray<FSongSection>& GetSections() const;
	UE_API int32 GetNumSections() const;
	UE_API float GetSectionStartMsAtMs(float Ms) const;
	UE_API float GetSectionEndMsAtMs(float Ms) const;
	UE_API const FSongSection* GetSectionAtMs(float Ms) const;
	UE_API const FSongSection* GetSectionAtTick(int32 Tick) const;
	UE_API int32 GetSectionIndexAtTick(int32 Tick) const;
	/** Section's index in the section map, or INDEX_NONE if no section contains its start. */
	UE_API int32 GetSectionIndex(const FSongSection& Section) const;
	UE_API const FSongSection* GetSectionWithName(const FString& Name) const;
	UE_API FString GetSectionNameAtMs(float Ms) const;
	UE_API FString GetSectionNameAtTick(int32 Tick) const;
	UE_API float GetSectionLengthMsAtMs(float Ms) const;
	UE_API float GetSectionLengthMsAtTick(int32 Tick) const;
	UE_API bool SectionMapIsEmpty() const;

	// chords
	UE_API const FChordMapPoint* GetChordAtMs(float Ms) const;
	UE_API const FChordMapPoint* GetChordAtTick(int32 Tick) const;
	UE_API FName GetChordNameAtMs(float Ms) const;
	UE_API FName GetChordNameAtTick(int32 Tick) const;
	UE_API float GetChordLengthMsAtMs(float Ms) const;
	UE_API float GetChordLengthMsAtTick(int32 Tick) const;
	UE_API bool ChordMapIsEmpty() const;

	// length
	UE_API float GetSongLengthMs() const;
	UE_API int32 GetSongLengthBeats() const;
	UE_API float GetSongLengthBars() const;
	UE_API bool LengthIsAPerfectSubdivision() const;
	UE_API FString GetSongLengthString() const;

	UE_API int32 QuantizeTickToAnyNearestSubdivision(int32 InTick, EMidiFileQuantizeDirection Direction, EMidiClockSubdivisionQuantization& Division) const;
	UE_API int32 QuantizeTickToNearestSubdivision(int32 InTick, EMidiFileQuantizeDirection Direction, EMidiClockSubdivisionQuantization Division) const;
	UE_API void GetTicksForNearestSubdivision(int32 InTick, EMidiClockSubdivisionQuantization Division, int32& LowerTick, int32& UpperTick) const;

	virtual const FSongLengthData& GetSongLengthData() const = 0;
	
	// engine level music types
	UE_API FMusicalTime SecondsToMusicalTime(double Seconds) const;
	UE_API FMusicalTime BarToMusicalTime(float Bar) const; // Bar is zero indexed, includes count-in.
	UE_API FMusicalTime TickToMusicalTime(float Tick) const;
	UE_API int32 MusicalTimeToTick(const FMusicalTime& MusicalTime, EMidiFileQuantizeDirection Rounding = EMidiFileQuantizeDirection::Nearest) const;

protected:
	friend struct FSongMaps;
	friend struct FSongMapsWithAlternateTempoSource;
	virtual const FTempoMap& GetTempoMap() const = 0;
	virtual const FBeatMap& GetBeatMap() const = 0;
	virtual const FBarMap& GetBarMap() const = 0;
	virtual const FSectionMap& GetSectionMap() const = 0;
	virtual const FChordProgressionMap& GetChordMap() const = 0;

private:
	// Steps Tick by Count subdivisions, earlier for a negative Count, each sized by the time signature it lies in.
	// None has no length, and ticks before the song take the first time signature.
	float StepSubdivisions(float Tick, EMidiClockSubdivisionQuantization Subdivision, int32 Count) const;
};


/**
 * FSongMaps encapsulates a number of other musical/midi map types
 * that are very useful for musical gameplay and interactivity. 
 * 
 * With this class and the current playback position of a piece of music you can
 * do things like determine the current Bar | Beat | Tick, song section, tempo,
 * chord, etc.
 */
USTRUCT(BlueprintType)
struct FSongMaps 
#if CPP
	: public ISongMapEvaluator
#endif
{
	GENERATED_BODY()

public:
	UE_API FSongMaps();
	UE_API FSongMaps(float Bpm, int32 TimeSigNumerator, int32 TimeSigDenominator);
	UE_API FSongMaps(const ISongMapEvaluator& Other);
	virtual ~FSongMaps() = default;

	UE_API bool operator==(const FSongMaps& Other) const;

	UE_API void Init(int32 InTicksPerQuarterNote);
	UE_API void Copy(const ISongMapEvaluator& Other, int32 StartTick = 0, int32 EndTick = std::numeric_limits<int32>::max());

	// For importing...
	UE_API bool LoadFromStdMidiFile(const FString& FilePath);
	UE_API bool LoadFromStdMidiFile(void* Buffer, int32 BufferSize, const FString& Filename);
	UE_API bool LoadFromStdMidiFile(TSharedPtr<FArchive> Archive, const FString& Filename);

	//** BEGIN Support for IMusicMapSource
	UE_API void FillInFrameBasedMusicMap(UFrameBasedMusicMap* Map) const;
	//** END Support for IMusicMapSource

	// tracks
	TArray<FString>& GetTrackNames() { return TrackNames; }
	const TArray<FString>& GetTrackNames() const { return TrackNames; }
	UE_API FString GetTrackName(int32 Index) const;
	bool TrackNamesIsEmpty() const { return TrackNames.IsEmpty(); }
	void EmptyTrackNames() { TrackNames.Empty(); }

	void EmptyTempoMap() { TempoMap.Empty(); }
	void EmptyBeatMap() { BeatMap.Empty(); }
	void EmptyBarMap() { BarMap.Empty(); }
	UE_API void SetLengthTotalBars(int32 Bars);
	void EmptySectionMap() { SectionMap.Empty(); }
	void EmptyChordMap() { ChordMap.Empty(); }

	UE_API void EmptyAllMaps();
	UE_API bool IsEmpty() const;

	// BEGIN ISongMapEvaluator overrides (Immutable access to maps)
	virtual const FTempoMap& GetTempoMap() const override { return TempoMap; }
	virtual const FBeatMap& GetBeatMap() const override { return BeatMap; }
	virtual const FBarMap& GetBarMap() const override { return BarMap; }
	virtual const FSectionMap& GetSectionMap() const override { return SectionMap; }
	virtual const FChordProgressionMap& GetChordMap() const override { return ChordMap; }
	virtual const FSongLengthData& GetSongLengthData() const override { return LengthData; }
	// END ISongMapEvaluator overrides

	FTempoMap& GetTempoMap() { return TempoMap; }
	FBeatMap& GetBeatMap() { return BeatMap; }
	FBarMap& GetBarMap() { return BarMap; }
	FSectionMap& GetSectionMap() { return SectionMap; }
	FChordProgressionMap& GetChordMap() { return ChordMap; }
	FSongLengthData& GetSongLengthData() { return LengthData; }

	UE_API void SetStartBar(int32 StartBar);
	UE_API void SetSongLengthTicks(int32 NewLengthTicks);
	UE_API void FinalizeBarMap(int32 InLastTick);

	UE_API void AddTempoChange(int32 Tick, float QuarterNotesPerMinute);
	UE_API void AddTimeSigChange(int32 Tick, int32 TimeSigNum, int32 TimeSigDenom);

	UE_API bool AddTempoInfoPoint(int32 MicrosecondsPerQuarterNote, int32 Tick, bool SortNow = true);
	UE_API bool AddTimeSignatureAtBarIncludingCountIn(int32 BarIndex, int32 InNumerator, int32 InDenominator, bool SortNow = true, bool FailOnError = true);

protected:
	friend class FSongMapReceiver;
	friend class HarmonixMetasound::FMidiClock;

	UPROPERTY()
	FTempoMap TempoMap;
	UPROPERTY()
	FBarMap BarMap;
	UPROPERTY()
	FBeatMap BeatMap;
	UPROPERTY()
	FSectionMap SectionMap;
	UPROPERTY()
	FChordProgressionMap ChordMap;
	UPROPERTY()
	TArray<FString>	TrackNames;

private:
	UPROPERTY()
	FSongLengthData LengthData;


	UE_API void StringLengthToMT(const FString& LengthString, int32& OutBars, int32& OutTicks);
	UE_API bool ReadWithReader(FStdMidiFileReader& Reader);
	UE_API bool FinalizeRead(IMidiReader* Reader);
};

struct FSongMapsWithAlternateTempoSource : public ISongMapEvaluator
{
public:
	FSongMapsWithAlternateTempoSource(const TSharedPtr<const ISongMapEvaluator>& SongMapsWithTempo, const TSharedPtr<const ISongMapEvaluator>& SongMapsWithOthers)
		: SongMapsWithTempoMap(SongMapsWithTempo)
		, SongMapsWithOtherMaps(SongMapsWithOthers)
	{}

	FSongMapsWithAlternateTempoSource(const TSharedPtr<const ISongMapEvaluator>& SongMaps)
		: SongMapsWithTempoMap(SongMaps)
		, SongMapsWithOtherMaps(SongMaps)
	{
	}

	FSongMapsWithAlternateTempoSource& operator=(const TSharedPtr<const FSongMapsWithAlternateTempoSource>& Other)
	{
		SongMapsWithTempoMap = Other->SongMapsWithTempoMap;
		SongMapsWithOtherMaps = Other->SongMapsWithOtherMaps;
		return *this;
	}

	virtual ~FSongMapsWithAlternateTempoSource() = default;

	operator bool() const 
	{
		return SongMapsWithTempoMap.IsValid() && SongMapsWithOtherMaps.IsValid();
	}

	const TSharedPtr<const ISongMapEvaluator>& GetSongMapsWithTempoMap() const { return SongMapsWithTempoMap; }
	const TSharedPtr<const ISongMapEvaluator>& GetSongMapsWithOtherMaps() const { return SongMapsWithOtherMaps; }

	bool AllMapsHaveOneSource() const { return SongMapsWithTempoMap == SongMapsWithOtherMaps; }

protected:
	UE_API virtual const FTempoMap& GetTempoMap() const override;
	UE_API virtual const FBeatMap& GetBeatMap() const override;
	UE_API virtual const FBarMap& GetBarMap() const override;
	UE_API virtual const FSectionMap& GetSectionMap() const override;
	UE_API virtual const FChordProgressionMap& GetChordMap() const override;
	UE_API virtual const FSongLengthData& GetSongLengthData() const override;

	TSharedPtr<const ISongMapEvaluator> SongMapsWithTempoMap;
	TSharedPtr<const ISongMapEvaluator> SongMapsWithOtherMaps;
};

#undef UE_API
