// Copyright Epic Games, Inc. All Rights Reserved.
// The capture points of a state cache: the frames captured at consecutive ordinals, the newest one provisional until the spacing since the last committed point passes or a state lands in it.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/NumericLimits.h"

#define UE_API CADENCE_API

namespace UE::Cadence
{
	/** Capacity points by ordinal; frames grow with the ordinal, so a frame is found by bisection. */
	struct FCadenceCaptureRing
	{
		struct FPoint
		{
			uint64 Frame = TNumericLimits<uint64>::Max();
			double InstantSeconds = 0.0;
			bool bCommitted = false;
		};

		/** Sizes the ring for Capacity points at least MinSpacingSeconds apart once committed, forgetting every point. */
		UE_API void Reset(int32 InCapacity, double InMinSpacingSeconds);
		UE_API void Empty();

		int32 Capacity() const
		{
			return Points.Num();
		}

		bool HasAny() const
		{
			return NewestOrdinal != INDEX_NONE;
		}

		int64 Newest() const
		{
			return NewestOrdinal;
		}

		/** The oldest ordinal the ring still holds; INDEX_NONE while empty. */
		int64 Oldest() const
		{
			if (NewestOrdinal == INDEX_NONE)
			{
				return INDEX_NONE;
			}
			const int64 Depth = static_cast<int64>(Points.Num());
			return (NewestOrdinal + 1 > Depth) ? (NewestOrdinal + 1 - Depth) : 0;
		}

		/** The point at Ordinal while the ring holds it. */
		const FPoint* PointAt(int64 Ordinal) const
		{
			return (Ordinal != INDEX_NONE && Ordinal >= Oldest() && Ordinal <= NewestOrdinal) ? &Points[Ordinal % Points.Num()] : nullptr;
		}

		FPoint* PointAt(int64 Ordinal)
		{
			return const_cast<FPoint*>(const_cast<const FCadenceCaptureRing*>(this)->PointAt(Ordinal));
		}

		/** The frame of the oldest held point, Max while empty. */
		uint64 OldestFrame() const
		{
			const FPoint* Point = PointAt(Oldest());
			return Point ? Point->Frame : TNumericLimits<uint64>::Max();
		}

		uint64 NewestFrame() const
		{
			const FPoint* Point = PointAt(NewestOrdinal);
			return Point ? Point->Frame : TNumericLimits<uint64>::Max();
		}

		/** The ordinal whose point captured Frame, or INDEX_NONE. */
		UE_API int64 FindOrdinal(uint64 Frame) const;

		/** The first ordinal whose point captured Frame or a later frame, or INDEX_NONE when every point is older. */
		UE_API int64 FindOrdinalAtOrPast(uint64 Frame) const;

		/** The last ordinal whose point captured Frame or an earlier frame, or INDEX_NONE when every point is newer. */
		UE_API int64 FindOrdinalAtOrBefore(uint64 Frame) const;

		/** The point a frame lands in: the one that captured it or the first after it, while the frame is inside the held span; INDEX_NONE before the oldest point or past the newest. */
		UE_API int64 FindLandingOrdinal(uint64 Frame) const;

		/** Captures Frame at InstantSeconds: into the newest point while it is provisional, else into a new one; a frame at or before the newest point's starts the ring over. Returns the ordinal written. */
		UE_API int64 Open(uint64 Frame, double InstantSeconds);

		/** Marks Frame's point committed, as a landed state or an assumption does; false when no point holds Frame. */
		UE_API bool Commit(uint64 Frame);
		/** Commit for a point already found by ordinal. */
		UE_API bool CommitAt(int64 Ordinal);

		/** Committed points among those held. */
		UE_API int32 NumCommitted() const;

		double MinSpacingSeconds = 0.0;

	private:
		TArray<FPoint> Points;
		int64 NewestOrdinal = INDEX_NONE;
		double LastCommittedInstantSeconds = -1.0;
	};
}

#undef UE_API
