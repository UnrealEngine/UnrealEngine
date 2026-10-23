// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Analysis/MidiClockSongPos.h"

#include "Misc/Optional.h"

namespace HarmonixMetasound::Analysis
{
	// Five 50ms anchor windows. Healthy play never reaches it, and a dead stream holds here rather than running away.
	static constexpr double MaxExtrapolationSeconds = 0.250;

	TOptional<FAnchoredSongTime> FMidiClockSongPositionHistory::GetSongTimeAtPlatformTime(const ISongMapEvaluator& SongMaps, double PlatformTimeSeconds) const
	{
		if (SampleRate <= 0.0f)
		{
			return {};
		}

		// Walk back for the two anchors bracketing PlatformTimeSeconds. AfterAnchor keeps being overwritten,
		// converging on the earliest one above the target.
		TOptional<FMidiClockSongPosition> BeforeAnchor;
		TOptional<FMidiClockSongPosition> AfterAnchor;
		TOptional<FMidiClockSongPosition> OldestBoundary;

		int32 Index = Positions.GetLastWriteIndex();
		int32 SlotsRemaining = Positions.NumWrittenSlots();
		while (SlotsRemaining-- > 0)
		{
			const auto Entry = Positions.GetEntryUnlocked(Index);
			if (Entry.Item->IsAnchor())
			{
				// Copied, not pointed at: the slot carries no lock. If the serial moves while we copy,
				// the writer lapped us, so stop with what we have.
				const FMidiClockSongPosition Candidate = *Entry.Item;
				if (Positions.GetEntryUnlocked(Index).Serial != Entry.Serial)
				{
					break;
				}

				if (Candidate.AnchorPlatformTime <= PlatformTimeSeconds)
				{
					BeforeAnchor = Candidate;
					break;
				}
				AfterAnchor = Candidate;

				// A discontinuous anchor must not be lerped with anything older, so keep walking with a fresh bracket.
				// The target then resolves on the older timeline, by lerp or by extrapolating its last anchor.
				if (Candidate.bDiscontinuous)
				{
					OldestBoundary = Candidate;
					AfterAnchor.Reset();
				}
			}
			Positions.DecrementIndex(Index);
		}

		// TempoMapTick, not UpToTick: it neither wraps at a loop nor carries a clock offset. Lerp in song seconds,
		// since tick rate depends on tempo too.
		auto SongTimeFor = [&SongMaps](const FMidiClockSongPosition& Pos) -> double
		{
			return (double)SongMaps.TickToMs((float)Pos.TempoMapTick) / 1000.0;
		};

		if (BeforeAnchor.IsSet() && AfterAnchor.IsSet())
		{
			const double Denom = AfterAnchor->AnchorPlatformTime - BeforeAnchor->AnchorPlatformTime;
			const double BeforeSongTime = SongTimeFor(*BeforeAnchor);
			if (Denom > 0.0)
			{
				const double p = (PlatformTimeSeconds - BeforeAnchor->AnchorPlatformTime) / Denom;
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

			// Extrapolate forward at the anchor's speed, then hold. A dead stream keeps reporting Playing,
			// so the check above cannot see it, and giving up instead would jump back to the fallback estimate.
			const double SecondsSinceAnchor = FMath::Min(PlatformTimeSeconds - BeforeAnchor->AnchorPlatformTime, MaxExtrapolationSeconds);
			return FAnchoredSongTime{ SongTimeFor(*BeforeAnchor) + SecondsSinceAnchor * BeforeAnchor->CurrentSpeed, *BeforeAnchor };
		}
		if (AfterAnchor.IsSet())
		{
			// Older than the ring holds. Extrapolate backward at its speed.
			return FAnchoredSongTime{ SongTimeFor(*AfterAnchor)
				- (AfterAnchor->AnchorPlatformTime - PlatformTimeSeconds) * AfterAnchor->CurrentSpeed, *AfterAnchor };
		}
		if (OldestBoundary.IsSet())
		{
			// Before a discontinuity with nothing older held, so the boundary itself is the best answer.
			return FAnchoredSongTime{ SongTimeFor(*OldestBoundary), *OldestBoundary };
		}
		return {};
	}
}
