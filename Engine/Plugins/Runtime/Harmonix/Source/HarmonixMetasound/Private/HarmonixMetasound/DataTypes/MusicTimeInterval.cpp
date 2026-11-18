// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/DataTypes/MusicTimeInterval.h"
#include "HarmonixMidi/MidiConstants.h"

FMusicTimeInterval::FMusicTimeInterval() = default;

FMusicTimeInterval::FMusicTimeInterval(EMidiClockSubdivisionQuantization InInterval, EMidiClockSubdivisionQuantization InOffset, int32 InIntervalMultiplier, int32 InOffsetMultiplier)
	: Interval(InInterval)
	, Offset(InOffset)
	, IntervalMultiplier(InIntervalMultiplier)
	, OffsetMultiplier(InOffsetMultiplier)
{

}

float FMusicTimeInterval::GetIntervalBeats(const FTimeSignature& TimeSignature) const
{
	return Harmonix::Midi::Constants::SubdivisionToBeats(Interval, TimeSignature) * IntervalMultiplier;
}

float FMusicTimeInterval::GetOffsetBeats(const FTimeSignature& TimeSignature) const
{
	const float IntervalBeats = GetIntervalBeats(TimeSignature);

	if (FMath::IsNearlyZero(IntervalBeats))
	{
		return 0.0f;
	}

	const float OffsetBeats = Harmonix::Midi::Constants::SubdivisionToBeats(Offset, TimeSignature) * OffsetMultiplier;
	return FMath::Fmod(OffsetBeats, IntervalBeats);
}

namespace Harmonix
{
	void IncrementTimestampByInterval(
		FMusicTimestamp& Timestamp,
		const FMusicTimeInterval& Interval,
		const FTimeSignature& TimeSignature)
	{
		// Get the pulse interval in beats
		const float IntervalBeats = Interval.GetIntervalBeats(TimeSignature);

		if (FMath::IsNearlyZero(IntervalBeats))
		{
			return;
		}

		Timestamp.IncrementByBeats(IntervalBeats, TimeSignature);
	}

	void IncrementTimestampByOffset(
		FMusicTimestamp& Timestamp,
		const FMusicTimeInterval& Interval,
		const FTimeSignature& TimeSignature)
	{
		// Get the offset in beats
		const float OffsetBeats = Interval.GetOffsetBeats(TimeSignature);

		if (FMath::IsNearlyZero(OffsetBeats))
		{
			return;
		}

		Timestamp.IncrementByBeats(OffsetBeats, TimeSignature);
	}
}
