// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "MusicTimeSpan.h"
#include "SongMaps.h"
#include "HAL/Platform.h"
#include "HarmonixMidi/BarMap.h"

struct ISongMapEvaluator;
namespace Harmonix
{
	struct FTimeRange
	{
		FTimeRange() {}
		
		FTimeRange(double Start, double Length)
			: Start(Start), Length(Length)
		{
		}
		
		double GetStart() const { return Start; }
		double GetEnd() const { return Start + Length; }
		double GetLength() const { return Length; }

		/**
		 * Wrap the Time between Start and End
		 * An empty time range pins the value to "Start"
		 */
		HARMONIXMIDI_API double WrapTimeToRange(double Time) const;

		bool IsTimeInRange(double Time) const
		{
			return Time >= Start && Time < GetEnd();
		}

	private:
		double Start = 0.0;
		double Length = 0.0;
	};
	
	/**
	 * An anchored range of musical time, with a Start and End timestamp
	 *
	 * Bar and beat are both 1-BASED, matching FMusicTimestamp: bar 1 beat 1 is the first beat of the
	 * song proper, and bars at or below 0 are count-in. Because both bounds are musical, a range
	 * survives tempo and time signature changes: it re-derives rather than sliding off the music.
	 *
	 * A bound can sit inside a bar, so this describes a loop a graph owns as faithfully as one
	 * requested in whole bars.
	 */
	struct FMusicTimeRange
	{
		FMusicTimeRange() { }
		
		FMusicTimeRange(FMusicTimestamp InStart, FMusicTimestamp InEnd)
			: Start(InStart)
			, End(InEnd)
		{
			// FMusicTimestamp orders lexicographically on (Bar, Beat), so this collapses an end
			// before the start to empty rather than letting the range invert.
			if (End < Start)
			{
				End = Start;
			}
		}
		
		HARMONIXMIDI_API FMusicTimeRange(const ISongMapEvaluator& Maps, FMusicTimestamp Start, float Length, EMusicTimeSpanLengthUnits LengthUnits);
		
		HARMONIXMIDI_API static FMusicTimeRange FromBars(int32 StartBar, int32 NumBars);

		HARMONIXMIDI_API static FMusicTimeRange FromTimeRange(const ISongMapEvaluator& Maps, const FTimeRange& TimeRange);

		HARMONIXMIDI_API FTimeRange ToTimeRange(const ISongMapEvaluator& Maps) const;

		HARMONIXMIDI_API FMusicTimestamp GetStart() const;

		HARMONIXMIDI_API FMusicTimestamp GetEnd() const;

		HARMONIXMIDI_API float GetLengthBeats(const ISongMapEvaluator& Maps) const;
		
		HARMONIXMIDI_API bool IsBarAligned() const;

		HARMONIXMIDI_API bool IsEmpty() const;

	private:

		FMusicTimestamp Start;
		FMusicTimestamp End;
	};
}
