// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMidi/MusicTimeInterval.h"

FMusicTimeInterval::FMusicTimeInterval() = default;

FMusicTimeInterval::FMusicTimeInterval(EMidiClockSubdivisionQuantization InInterval, EMidiClockSubdivisionQuantization InOffset, int32 InIntervalMultiplier, int32 InOffsetMultiplier)
	: Interval(InInterval)
	, Offset(InOffset)
	, IntervalMultiplier(InIntervalMultiplier)
	, OffsetMultiplier(InOffsetMultiplier)
{

}

bool FMusicTimeInterval::operator==(const FMusicTimeInterval& Other) const
{
	return Interval == Other.Interval
		&& Offset == Other.Offset
		&& IntervalMultiplier == Other.IntervalMultiplier
		&& OffsetMultiplier == Other.OffsetMultiplier;
}
