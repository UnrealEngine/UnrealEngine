// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMidi/MusicTimeRange.h"
#include "HarmonixMidi/SongMaps.h"

namespace Harmonix
{
	namespace
	{
		constexpr double MsPerSecond = 1000.0;

		/**
		 * The beat, counted from the start of the midi data, that Tick falls on.
		 *
		 * ISongMapEvaluator exposes FractionalBeatIncludingCountInToTick but not its inverse, which
		 * lives on FBarMap. Beat indices accumulate across time signature points, so subtracting two
		 * of these counts beats correctly even when the signature changes in between.
		 */
		float FractionalBeatIncludingCountInAtTick(const ISongMapEvaluator& Maps, float Tick)
		{
			const int32 TicksPerQuarterNote = Maps.GetTicksPerQuarterNote();

			const FTimeSignaturePoint* Point = Maps.GetTimeSignaturePointAtTick(FMath::FloorToInt32(Tick));
			if (!Point)
			{
				// No bar map, so assume 4/4 and a quarter note beat.
				return Tick / TicksPerQuarterNote;
			}

			const int32 Denominator = Point->TimeSignature.Denominator;
			int32 TicksPerBeat = Denominator > 0 ? (TicksPerQuarterNote * 4) / Denominator : 0;
			if (TicksPerBeat <= 0)
			{
				// No denominator, or one finer than the tick grid can express - the quotient
				// truncates to zero ticks per beat. Fall back to the quarter note rather than
				// dividing by it and handing back an infinity.
				TicksPerBeat = TicksPerQuarterNote;
			}
			return Point->BeatIndex + (Tick - Point->StartTick) / TicksPerBeat;
		}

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
				const float StartBar = Maps.TickToFractionalBarIncludingCountIn(StartTick);
				return Maps.FractionalBarIncludingCountInToTick(StartBar + Length);
			}
			case EMusicTimeSpanLengthUnits::Beats:
			{
				const float StartBeat = FractionalBeatIncludingCountInAtTick(Maps, StartTick);
				return Maps.FractionalBeatIncludingCountInToTick(StartBeat + Length);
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
		const float StartTick = FMath::RoundToFloat(Maps.MsToTick(static_cast<float>(TimeRange.GetStart() * MsPerSecond)));
		const float EndTick = FMath::RoundToFloat(Maps.MsToTick(static_cast<float>(TimeRange.GetEnd() * MsPerSecond)));

		return FMusicTimeRange(Maps.TickToMusicTimestamp(StartTick), Maps.TickToMusicTimestamp(EndTick));
	}

	FTimeRange FMusicTimeRange::ToTimeRange(const ISongMapEvaluator& Maps) const
	{
		const double StartSeconds = Maps.TickToMs(Maps.MusicTimestampToTick(Start)) / MsPerSecond;
		const double EndSeconds = Maps.TickToMs(Maps.MusicTimestampToTick(End)) / MsPerSecond;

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
		if (End.Bar == Start.Bar)
		{
			return End.Beat - Start.Beat;
		}
		
		const float StartBeat = FractionalBeatIncludingCountInAtTick(Maps, Maps.MusicTimestampToTick(Start));
		const float EndBeat = FractionalBeatIncludingCountInAtTick(Maps, Maps.MusicTimestampToTick(End));

		return EndBeat - StartBeat;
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
