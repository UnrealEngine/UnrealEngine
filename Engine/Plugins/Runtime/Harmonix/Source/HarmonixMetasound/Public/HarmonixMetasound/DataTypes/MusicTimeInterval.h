// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MidiClock.h"
#include "MusicTimeInterval.generated.h"

USTRUCT(BlueprintType)
struct HARMONIXMETASOUND_API FMusicTimeInterval
{
	GENERATED_BODY()

	FMusicTimeInterval();
	FMusicTimeInterval(EMidiClockSubdivisionQuantization InInterval, EMidiClockSubdivisionQuantization InOffset, int32 InIntervalMultiplier, int32 InOffsetMultiplier);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time Interval Settings")
	EMidiClockSubdivisionQuantization Interval = EMidiClockSubdivisionQuantization::Beat;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time Interval Settings")
	EMidiClockSubdivisionQuantization Offset = EMidiClockSubdivisionQuantization::Beat;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time Interval Settings")
	int32 IntervalMultiplier = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time Interval Settings")
	int32 OffsetMultiplier = 0;

	float GetIntervalBeats(const FTimeSignature& TimeSignature) const;
	float GetOffsetBeats(const FTimeSignature& TimeSignature) const;
};

namespace Harmonix
{
	HARMONIXMETASOUND_API void IncrementTimestampByInterval(
			FMusicTimestamp& Timestamp,
			const FMusicTimeInterval& Interval,
			const FTimeSignature& TimeSignature);

	HARMONIXMETASOUND_API void IncrementTimestampByOffset(
			FMusicTimestamp& Timestamp,
			const FMusicTimeInterval& Interval,
			const FTimeSignature& TimeSignature);

	HARMONIXMETASOUND_API void IncrementTimestampByBeats(
		FMusicTimestamp& Timestamp,
		float Beats,
		const FTimeSignature& TimeSignature);
}
