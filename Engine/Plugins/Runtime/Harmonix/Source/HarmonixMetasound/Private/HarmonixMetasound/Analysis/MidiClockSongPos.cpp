// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HarmonixMetasound/Analysis/MidiClockSongPos.h"

#include "Misc/Optional.h"

namespace HarmonixMetasound::Analysis
{
	// Five 50ms anchor windows. Healthy play never reaches it, and a dead stream holds here rather than running away.
	static constexpr double MaxExtrapolationSeconds = 0.250;

	TOptional<FAnchoredSongTime> FMidiClockSongPositionHistory::GetSongTimeAtPlatformTime(const ISongMapEvaluator& SongMaps,
		double PlatformTimeSeconds, double OffsetSeconds) const
	{
		if (SampleRate <= 0.0f)
		{
			return {};
		}
		const double TargetSeconds = PlatformTimeSeconds + OffsetSeconds;

		// Walk back for the two anchors bracketing TargetSeconds. AfterAnchor keeps being overwritten,
		// converging on the earliest one above the target.
		TOptional<FMidiClockSongPosition> BeforeAnchor;
		TOptional<FMidiClockSongPosition> AfterAnchor;
		TOptional<uint32> NewerSerial;

		int32 Index = Positions.GetLastWriteIndex();
		int32 SlotsRemaining = Positions.NumWrittenSlots();
		while (SlotsRemaining-- > 0)
		{
			// Each step back is one write older, so any other serial means the writer lapped us.
			// Unsigned subtraction, so this holds across serial wrap too.
			FMidiClockSongPosition Candidate;
			const uint32 Serial = Positions.CopyLocked(Index, Candidate);
			if (NewerSerial.IsSet() && Serial != *NewerSerial - 1)
			{
				break;
			}
			NewerSerial = Serial;

			if (Candidate.IsAnchor())
			{
				if (Candidate.AnchorPlatformTime <= TargetSeconds)
				{
					BeforeAnchor = Candidate;
					break;
				}
				AfterAnchor = Candidate;

				// A discontinuous anchor must not be lerped with anything older, so keep walking with a fresh bracket.
				// The target then resolves on the older timeline, by lerp or by extrapolating its last anchor.
				if (Candidate.bDiscontinuous)
				{
					AfterAnchor.Reset();
				}
			}
			Positions.DecrementIndex(Index);
		}

		// TempoMapTick, not UpToTick, so no tick shift. Lerp in song seconds, since tick rate depends on tempo too.
		auto SongTimeFor = [&SongMaps](const FMidiClockSongPosition& Pos) -> double
		{
			return SongMaps.TickToSeconds(Pos.TempoMapTick);
		};

		if (BeforeAnchor.IsSet() && AfterAnchor.IsSet())
		{
			const double Denom = AfterAnchor->AnchorPlatformTime - BeforeAnchor->AnchorPlatformTime;
			const double BeforeSongTime = SongTimeFor(*BeforeAnchor);
			if (Denom > 0.0)
			{
				const double p = (TargetSeconds - BeforeAnchor->AnchorPlatformTime) / Denom;
				return FAnchoredSongTime{ FMath::Lerp(BeforeSongTime, SongTimeFor(*AfterAnchor), p), *BeforeAnchor };
			}
			return FAnchoredSongTime{ BeforeSongTime, *BeforeAnchor };
		}
		if (BeforeAnchor.IsSet())
		{
			// Song time does not advance while stopped, so a pause or stop anchor holds where it is.
			// TODO anchor-only - force CurrentSpeed to zero on that anchor and this check goes away.
			if (!IsTransportAdvancing(BeforeAnchor->CurrentTransportState))
			{
				return FAnchoredSongTime{ SongTimeFor(*BeforeAnchor), *BeforeAnchor };
			}

			// Extrapolate at the anchor's speed. A dead stream still reports Playing, so cap the stretch up to
			// PlatformTimeSeconds and hold there. The offset then projects from that.
			const double SecondsSinceAnchor =
				FMath::Min(PlatformTimeSeconds - BeforeAnchor->AnchorPlatformTime, MaxExtrapolationSeconds) + OffsetSeconds;
			return FAnchoredSongTime{ SongTimeFor(*BeforeAnchor) + SecondsSinceAnchor * BeforeAnchor->CurrentSpeed, *BeforeAnchor };
		}
		// Before the first anchor held there was no song time yet, so there is none to give.
		return {};
	}
}
