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

	/** How the dabs of a stroke turn the brush alpha. */
	struct FMeshPaintDabOrientation
	{
		/** World up of the view, the tangent of dabs that do not follow the path. */
		FVector ViewUp = FVector::UpVector;
		bool bFollowPath = false;
	};

	/**
	 * Turns the hits of a drag into dabs, one each time the stroke has travelled a spacing along the surface.
	 * The distance is measured along the path of the hits and not in a straight line from the last dab, so a stroke that
	 * curves back around its last dab still gets its dabs.
	 */
	class FMeshPaintDabPlacer
	{
	public:
		/** Forgets the last dab and drops a dab waiting for a direction, so the next hit places one. Call when a stroke starts or is cancelled. */
		void Reset()
		{
			LastHitLocation.Reset();
			DistanceSinceLastDab = 0.0;
			HeldDab.Reset();
			LastDabLocation.Reset();
		}

		/**
		 * Hits in drag order. A miss ends the current run, so the next hit starts a new one without bridging the gap.
		 * When the dabs follow the path, the first dab of a run waits for the next one to know its direction.
		 */
		void AddHits(TConstArrayView<FMeshPaintTraceHit> InHits, const double InSpacing, const bool bInErase, FMeshPaintDabOrientation const& InOrientation, TArray<FMeshPaintDab>& InOutDabs)
		{
			// Follow Path may have been turned off during the stroke.
			if (!InOrientation.bFollowPath)
			{
				Flush(InOrientation, InOutDabs);
			}

			for (FMeshPaintTraceHit const& Hit : InHits)
			{
				if (!Hit.bHit)
				{
					Flush(InOrientation, InOutDabs);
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

				FMeshPaintDab Dab;
				Dab.Location = Hit.Location;
				Dab.Normal = Hit.Normal;
				Dab.bErase = bInErase;

				if (!InOrientation.bFollowPath)
				{
					Dab.Tangent = InOrientation.ViewUp;
				}
				else if (HeldDab.IsSet())
				{
					Dab.Tangent = Dab.Location - HeldDab->Location;
					HeldDab->Tangent = Dab.Tangent;
					InOutDabs.Add(HeldDab.GetValue());
					HeldDab.Reset();
				}
				else if (LastDabLocation.IsSet())
				{
					Dab.Tangent = Dab.Location - LastDabLocation.GetValue();
				}
				else
				{
					HeldDab = Dab;
					continue;
				}

				LastDabLocation = Dab.Location;
				InOutDabs.Add(Dab);
			}
		}

		/** Emits a dab that is still waiting for a direction. Call when the stroke ends. */
		void Flush(FMeshPaintDabOrientation const& InOrientation, TArray<FMeshPaintDab>& InOutDabs)
		{
			if (!HeldDab.IsSet())
			{
				return;
			}

			HeldDab->Tangent = InOrientation.ViewUp;
			LastDabLocation = HeldDab->Location;
			InOutDabs.Add(HeldDab.GetValue());
			HeldDab.Reset();
		}

	private:
		/** The previous hit of the run. Unset until the run has its first hit, which gets a dab. */
		TOptional<FVector> LastHitLocation;
		/** Distance travelled along the hits since the last dab. */
		double DistanceSinceLastDab = 0.0;
		/** First dab of a run that follows the path, waiting for the next dab to give it a direction. */
		TOptional<FMeshPaintDab> HeldDab;
		/** Location of the last dab emitted in the run, the direction of the next dab comes from it. */
		TOptional<FVector> LastDabLocation;
	};
}
