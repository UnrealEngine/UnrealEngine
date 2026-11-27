// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "MeshPaintCore.h"
#include "Misc/Optional.h"

/**
 * Turns a cursor drag into brush dabs that are spaced by distance along the surface, so that a stroke
 * looks the same whatever the frame rate.
 */
namespace UE::MeshPaintingToolset
{
	/**
	 * How many rays to trace between two cursor positions.
	 * Normally enough for consecutive hits to be about half a spacing apart. That is limited to 256 rays, for cost. Past the
	 * limit the rays are at least never further apart than the brush radius, so that a long fast move with a small brush
	 * gives a continuous stroke and not a dotted one, up to a hard limit of 4096 rays.
	 */
	inline int32 ComputeNumTraceSteps(const double InWorldDistance, const double InSpacing, const double InBrushRadius)
	{
		const double PreferredMaxNumSteps = 256.0;
		const double HardMaxNumSteps = 4096.0;
		if (InWorldDistance <= 0.0)
		{
			return 1;
		}

		// Hits half a spacing apart keep a dab from landing more than half a spacing past its place.
		const double StepLength = InSpacing * 0.5;
		// Compared as doubles, a long move over a small spacing does not fit an integer.
		const double PreferredNumSteps = (StepLength > UE_DOUBLE_SMALL_NUMBER) ? FMath::CeilToDouble(InWorldDistance / StepLength) : HardMaxNumSteps;
		if (PreferredNumSteps <= PreferredMaxNumSteps)
		{
			return (int32)FMath::Max(PreferredNumSteps, 1.0);
		}

		const double CoverageNumSteps = (InBrushRadius > UE_DOUBLE_SMALL_NUMBER) ? FMath::CeilToDouble(InWorldDistance / InBrushRadius) : HardMaxNumSteps;
		return (int32)FMath::Clamp(CoverageNumSteps, PreferredMaxNumSteps, HardMaxNumSteps);
	}

	/**
	 * Turns the hits of a drag into dabs, one each time the stroke has travelled a spacing along the surface.
	 * The distance is measured along the path of the hits and not in a straight line from the last dab, so a stroke that
	 * curves back around its last dab still gets its dabs.
	 */
	class FMeshPaintDabPlacer
	{
	public:
		/** Forgets the last dab, so the next hit places one. Call when a stroke starts. */
		void Reset()
		{
			LastHitLocation.Reset();
			DistanceSinceLastDab = 0.0;
		}

		/** Hits in drag order. A miss ends the current run, so the next hit starts a new one without bridging the gap. */
		void AddHits(TConstArrayView<FMeshPaintTraceHit> InHits, const double InSpacing, const bool bInErase, TArray<FMeshPaintDab>& InOutDabs)
		{
			for (FMeshPaintTraceHit const& Hit : InHits)
			{
				if (!Hit.bHit)
				{
					Reset();
					continue;
				}

				if (LastHitLocation.IsSet())
				{
					DistanceSinceLastDab += FVector::Distance(LastHitLocation.GetValue(), Hit.Location);
					LastHitLocation = Hit.Location;
					if (DistanceSinceLastDab < InSpacing)
					{
						continue;
					}
				}
				LastHitLocation = Hit.Location;
				DistanceSinceLastDab = 0.0;

				FMeshPaintDab& Dab = InOutDabs.AddDefaulted_GetRef();
				Dab.Location = Hit.Location;
				Dab.Normal = Hit.Normal;
				Dab.bErase = bInErase;
			}
		}

	private:
		/** The previous hit of the run. Unset until the run has its first hit, which gets a dab. */
		TOptional<FVector> LastHitLocation;
		/** Distance travelled along the hits since the last dab. */
		double DistanceSinceLastDab = 0.0;
	};
}
