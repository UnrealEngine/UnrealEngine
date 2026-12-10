// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HarmonixMidi/MusicTimeRange.h"
#include "HarmonixMidi/SongMaps.h"

namespace Harmonix
{
	namespace
	{
		/**
		 * The tick a span of Length units ends on, starting from StartTick.
		 *
		 * Bars and Beats are the only units whose size depends on where you are in the song, so they
		 * convert to a bar or beat count, advance there, and convert back - which walks whatever time
		 * signature changes fall inside the span. Every other unit is a fixed note value: its tick
		 * size is the same everywhere, so one multiply covers the whole length.
		 */
		float TickAtEndOfSpan(const ISongMapEvaluator& Maps, float StartTick, float Length, EMusicTimeSpanLengthUnits LengthUnits)
		{
			switch (LengthUnits)
			{
			case EMusicTimeSpanLengthUnits::Bars:
			{
				const float StartBar = Maps.TickToBar(StartTick);
				return Maps.BarToTick(StartBar + Length);
			}
			case EMusicTimeSpanLengthUnits::Beats:
			{
				return Maps.BeatToTick(Maps.TickToBeat(StartTick) + Length);
			}
			default:
				return StartTick + Length * MusicalTimeSpan::CalculateMusicalSpanLengthTicks(LengthUnits, Maps, FMath::FloorToInt32(StartTick));
			}
		}
	}

	double FTimeRange::WrapTimeToRange(double Time) const
	{
		// An empty range has nowhere to wrap to, and Fmod reports an error on a zero divisor.
		if (Length <= 0.0)
		{
			return Start;
		}

		double Offset = FMath::Fmod(Time - Start, Length);
		if (Offset < 0.0)
		{
			Offset += Length;
		}

		const double Wrapped = Start + Offset;
		return Wrapped < GetEnd() ? Wrapped : Start;
	}

	FMusicTimeRange::FMusicTimeRange(const ISongMapEvaluator& Maps, FMusicTimestamp Start, float Length, EMusicTimeSpanLengthUnits LengthUnits)
		: Start(Start)
		, End(Start)
	{
		if (Length <= 0.0f)
		{
			return;
		}

		const float StartTick = Maps.MusicTimestampToTick(Start);
		End = Maps.TickToMusicTimestamp(TickAtEndOfSpan(Maps, StartTick, Length, LengthUnits));
	}

	FMusicTimeRange FMusicTimeRange::FromBars(int32 StartBar, int32 NumBars)
	{
		if (NumBars <= 0)
		{
			return FMusicTimeRange();
		}

		return FMusicTimeRange(FMusicTimestamp(StartBar, 1.0f), FMusicTimestamp(StartBar + NumBars, 1.0f));
	}

	FMusicTimeRange FMusicTimeRange::FromTimeRange(const ISongMapEvaluator& Maps, const FTimeRange& TimeRange)
	{
		// Ticks are integral, but the trip through milliseconds lands a hair either side of the
		// grid. TickToMusicTimestamp truncates, so a tick one ULP below a bar line would come back
		// spelled as the last beat of the bar before it.
		const float StartTick = FMath::RoundToFloat(Maps.SecondsToTick(TimeRange.GetStart()));
		const float EndTick = FMath::RoundToFloat(Maps.SecondsToTick(TimeRange.GetEnd()));

		return FMusicTimeRange(Maps.TickToMusicTimestamp(StartTick), Maps.TickToMusicTimestamp(EndTick));
	}

	FTimeRange FMusicTimeRange::ToTimeRange(const ISongMapEvaluator& Maps) const
	{
		const double StartSeconds = Maps.TickToSeconds(Maps.MusicTimestampToTick(Start));
		const double EndSeconds = Maps.TickToSeconds(Maps.MusicTimestampToTick(End));

		return FTimeRange(StartSeconds, EndSeconds - StartSeconds);
	}

	FMusicTimestamp FMusicTimeRange::GetStart() const
	{
		return Start;
	}

	FMusicTimestamp FMusicTimeRange::GetEnd() const
	{
		return End;
	}

	float FMusicTimeRange::GetLengthBeats(const ISongMapEvaluator& Maps) const
	{
		return Maps.TickToBeat(Maps.MusicTimestampToTick(End)) - Maps.TickToBeat(Maps.MusicTimestampToTick(Start));
	}

	bool FMusicTimeRange::IsBarAligned() const
	{
		return Start.Beat == 1.0f && End.Beat == 1.0f;
	}


	bool FMusicTimeRange::IsEmpty() const
	{
		return Start == End;
	}
}
