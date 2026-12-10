// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "HarmonixMidi/MidiSongPos.h"
#include "HarmonixMidi/BarMap.h"
#include "HarmonixMidi/MusicTimeSpecifier.h"
#include "HarmonixMidi/MidiConstants.h"
#include "HarmonixMidi/SongMaps.h"

// -1 = less than, 1 = greater than, 0 = equal to

#include UE_INLINE_GENERATED_CPP_BY_NAME(MidiSongPos)
int32 SongPosCmp(const FMidiSongPos& lhs, const FMidiSongPos& rhs)
{
	// can't use bar alone because of floating point. 
	// so use bar first and then "rounded" beat.
		
	// bar
	if (lhs.Timestamp.Bar < rhs.Timestamp.Bar)
	{
		return -1;
	}
	else if (lhs.Timestamp.Bar > rhs.Timestamp.Bar)
	{
		return 1;
	}

	// beat
	if (Harmonix::Midi::Constants::RoundToStandardBeatPrecision(lhs.Timestamp.Beat, lhs.TimeSignature.Denominator) ==
		Harmonix::Midi::Constants::RoundToStandardBeatPrecision(rhs.Timestamp.Beat, rhs.TimeSignature.Denominator))
	{
		return 0;
	}
	if (lhs.Timestamp.Beat < rhs.Timestamp.Beat)
	{
		return -1;
	}
	return 1;
}

// operators
bool FMidiSongPos::operator<(const FMidiSongPos& rhs) const
{
	return SongPosCmp(*this, rhs) == -1;
}

bool FMidiSongPos::operator<=(const FMidiSongPos& rhs) const
{
	int32 cmp = SongPosCmp(*this, rhs);
	return cmp == -1 || cmp == 0;
}

bool FMidiSongPos::operator>(const FMidiSongPos& rhs) const
{
	return SongPosCmp(*this, rhs) == 1;
}

bool FMidiSongPos::operator>=(const FMidiSongPos& rhs) const
{
	int32 cmp = SongPosCmp(*this, rhs);
	return cmp == 1 || cmp == 0;
}

FMidiSongPos FMidiSongPos::Lerp(const FMidiSongPos& A, const FMidiSongPos& B, float Alpha)
{
	FMidiSongPos Result;
	Result.SecondsIncludingCountIn = FMath::Lerp(A.SecondsIncludingCountIn, B.SecondsIncludingCountIn, Alpha);
	Result.SecondsFromBarOne = FMath::Lerp(A.SecondsFromBarOne, B.SecondsFromBarOne, Alpha);
	Result.TimeSignature = A.TimeSignature;
	Result.AuthoredTempo = A.AuthoredTempo;
	Result.Speed = FMath::Lerp(A.Speed, B.Speed, Alpha);
	Result.CurrentSongSection = (Alpha < 0.5f) ? A.CurrentSongSection : B.CurrentSongSection;
	Result.BarsIncludingCountIn = FMath::Lerp(A.BarsIncludingCountIn, B.BarsIncludingCountIn, Alpha);
	Result.BeatsIncludingCountIn = FMath::Lerp(A.BeatsIncludingCountIn, B.BeatsIncludingCountIn, Alpha);
	
	// infer start bar...
	int32 StartBar = A.Timestamp.Bar - FMath::FloorToInt32(A.BarsIncludingCountIn);
	
	Result.Timestamp.Bar = FMath::FloorToInt32(Result.BarsIncludingCountIn) + StartBar;
	Result.Timestamp.Beat = FMath::Fractional(Result.BarsIncludingCountIn) * Result.TimeSignature.Numerator + 1.0f;
	if (FMath::FloorToInt32(Result.BeatsIncludingCountIn) == FMath::FloorToInt32(A.BeatsIncludingCountIn))
	{
		Result.BeatType = A.BeatType;
	}
	else
	{
		Result.BeatType = B.BeatType;
	}
	return Result;
}

bool FMidiSongPos::operator==(const FMidiSongPos& rhs) const
{
	return SongPosCmp(*this, rhs) == 0;
}

float FMidiSongPos::GetAuthoredBeatsPerMinute() const
{
	// if we have a tempo set, we should have a time signature.
	ensure(TimeSignature.Denominator != 0 || AuthoredTempo == 0);
	return AuthoredTempo * TimeSignature.GetBeatsPerQuarterNote();
}


void FMidiSongPos::Reset()
{
	SecondsFromBarOne = 0.0f;
	SecondsIncludingCountIn = 0.0f;
	TimeSignature = FTimeSignature::Zero;
	AuthoredTempo = 0.0f;
	Timestamp.Reset();
	BarsIncludingCountIn = 0.0f;
	BeatsIncludingCountIn = 0.0f;
	BeatType = EMusicalBeatType::Normal;
	CurrentSongSection = FSongSection();
	Speed = 1.0f;
}

void FMidiSongPos::SetByMs(float InMsIncludingCountIn, float InBpm, const FTimeSignature& InTimeSignature, int32 StartBar)
{
	// first some numbers we will need...
	float QuarterNotesPerSecond = InBpm / 60.0f;
	float BeatsPerSecond       = QuarterNotesPerSecond * InTimeSignature.GetBeatsPerQuarterNote();
	float TotalBeats           = BeatsPerSecond * (InMsIncludingCountIn / 1000.0f);
	float BeatsPerBar          = (float)InTimeSignature.Numerator; // simple assumption given lack of SongMaps!
	int32 BeatsOfCountIn       = (1 - StartBar) * InTimeSignature.Numerator;
	float CountInSeconds       = BeatsPerSecond > 0.0f ? (float)BeatsOfCountIn / BeatsPerSecond : 0.0f;

	SecondsIncludingCountIn = InMsIncludingCountIn / 1000.0f;
	SecondsFromBarOne       = SecondsIncludingCountIn - CountInSeconds;
	TimeSignature           = InTimeSignature;
	AuthoredTempo           = InBpm;
	Speed                   = 1.0f;
	BarsIncludingCountIn    = InTimeSignature.Numerator > 0 ? TotalBeats / InTimeSignature.Numerator : 0.0f;
	BeatsIncludingCountIn   = TotalBeats;
	Timestamp.Bar = FMath::FloorToInt32(BarsIncludingCountIn) + StartBar;
	Timestamp.Beat = FMath::Fractional(BarsIncludingCountIn) * InTimeSignature.Numerator + 1.0f;
}

void FMidiSongPos::SetByMs(float InMsIncludingCountIn, const ISongMapEvaluator& Map, float InSpeed)
{
	float Tick = Map.MsToTick(InMsIncludingCountIn);
	SetByMsAndTick(InMsIncludingCountIn, Tick, Map, InSpeed);
}

void FMidiSongPos::SetByTick(float InTick, const ISongMapEvaluator& Map, float InSpeed)
{
	float MsIncludingCountIn = Map.TickToMs(InTick);
	SetByMsAndTick(MsIncludingCountIn, InTick, Map, InSpeed);
}

void FMidiSongPos::SetByMsAndTick(float InMsIncludingCountIn, float InTick, const ISongMapEvaluator& Map, float InSpeed)
{
	Speed = InSpeed;
	Timestamp = Map.TickToMusicTimestamp(InTick);

	const FTimeSignature* TimeSig = Map.GetTimeSignatureAtTick(int32(InTick));
	SecondsIncludingCountIn = InMsIncludingCountIn / 1000.0f;
	SecondsFromBarOne       = SecondsIncludingCountIn - Map.GetCountInSeconds();
	TimeSignature           = TimeSig ? *TimeSig : FTimeSignature{};
	AuthoredTempo           = Map.GetTempoAtTick(int32(InTick));
	BarsIncludingCountIn    = Map.TickToBar(InTick);

	const FSongSection* SongSection = Map.GetSectionAtTick(int32(InTick));
	CurrentSongSection = SongSection ? FSongSection(SongSection->Name, SongSection->StartTick, SongSection->LengthTicks) : FSongSection();

	int32 BeatPointIndex = 0;
	const FBeatMapPoint* BeatPoint = Map.GetBeatPointInfoAtTick(int32(InTick), &BeatPointIndex);
	if (BeatPoint != nullptr)
	{
		float TickInBeat = InTick - BeatPoint->StartTick;
		float FractionalPart = TickInBeat / BeatPoint->LengthTicks;
		BeatsIncludingCountIn = BeatPointIndex + FractionalPart;
		BeatType = BeatPoint->Type;
	}
	else
	{
		const FTimeSignaturePoint* TimeSigPoint = Map.GetTimeSignaturePointAtTick(int32(InTick));
		if (TimeSigPoint)
		{
			float BarAtTimeSig = BarsIncludingCountIn - TimeSigPoint->BarIndex;
			float FractPart = FMath::Fractional(BarAtTimeSig);
			BeatsIncludingCountIn = TimeSigPoint->BeatIndex + (BarAtTimeSig * TimeSigPoint->TimeSignature.Numerator);
		}
		else
		{
			BeatsIncludingCountIn = BarsIncludingCountIn * 4; // 4/4
		}
		BeatType = FMath::IsNearlyEqual(Timestamp.Beat, 1.0f) ? EMusicalBeatType::Downbeat : EMusicalBeatType::Normal;
	}
}
