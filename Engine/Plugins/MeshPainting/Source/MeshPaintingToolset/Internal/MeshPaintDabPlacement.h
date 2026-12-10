// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Ray.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "MeshPaintCore.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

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
	 * Traces the cursor rays of a drag, and rays in between when the cursor moved more than the spacing, so the hits follow
	 * the path of the cursor closely enough for FMeshPaintDabPlacer to space the dabs, whatever the cursor speed.
	 */
	class FMeshPaintStrokeTracer
	{
	public:
		/** Traces the rays, one hit per ray in the same order. */
		using FTraceRays = TFunctionRef<TArray<FMeshPaintTraceHit>(TConstArrayView<FRay>)>;

		/** Forgets the last ray, so the next one is traced alone. Call when a stroke starts, ends or is cancelled. */
		void Reset()
		{
			bHasLastRay = false;
			bLastRayHit = false;
			LastHitDistance = 0.0;
		}

		/** Traces InNewRay and the rays between the last one and it, and appends the hits in drag order. Returns the hit of InNewRay. */
		FMeshPaintTraceHit AddRay(FRay const& InNewRay, const double InSpacing, const double InBrushRadius, FTraceRays InTraceRays, TArray<FMeshPaintTraceHit>& InOutHits)
		{
			// The new ray is traced first: how far its hit is from the last one tells how many rays are needed in between.
			TArray<FMeshPaintTraceHit> NewHits = InTraceRays(MakeArrayView(&InNewRay, 1));
			check(NewHits.Num() == 1);
			if (bHasLastRay)
			{
				// Off the surface there is no hit to measure from, so the cursor move at the depth of the last hit stands in.
				const double MoveDistance = (bLastRayHit && NewHits[0].bHit)
					? FVector::Distance(LastHitLocation, NewHits[0].Location)
					: FVector::Distance(LastRay.PointAt(LastHitDistance), InNewRay.PointAt(LastHitDistance));

				const int32 NumSteps = ComputeNumTraceSteps(MoveDistance, InSpacing, InBrushRadius);
				if (NumSteps > 1)
				{
					TArray<FRay> InBetweenRays;
					InBetweenRays.Reserve(NumSteps - 1);
					for (int32 StepIndex = 1; StepIndex < NumSteps; ++StepIndex)
					{
						const double Alpha = (double)StepIndex / (double)NumSteps;
						InBetweenRays.Emplace(FMath::Lerp(LastRay.Origin, InNewRay.Origin, Alpha), FMath::Lerp(LastRay.Direction, InNewRay.Direction, Alpha));
					}
					InOutHits.Append(InTraceRays(InBetweenRays));
				}
			}

			const FMeshPaintTraceHit NewHit = NewHits[0];
			LastRay = InNewRay;
			bHasLastRay = true;
			bLastRayHit = NewHit.bHit;
			if (NewHit.bHit)
			{
				LastHitLocation = NewHit.Location;
				LastHitDistance = NewHit.Distance;
			}
			InOutHits.Append(MoveTemp(NewHits));
			return NewHit;
		}

	private:
		/** Cursor ray the hits were traced up to. */
		FRay LastRay;
		FVector LastHitLocation = FVector::ZeroVector;
		/** Distance along the cursor ray of the last hit. Estimates how far the cursor moved while it is off the surface. */
		double LastHitDistance = 0.0;
		bool bHasLastRay = false;
		bool bLastRayHit = false;
	};

	/**
	 * Adds dabs over time while the brush is held still, so paint builds up as with an airbrush. Holding still lays dabs as
	 * if the brush moved one radius per second, so slowing down to a stop builds up at the same pace. The dabs go through
	 * the stroke like any other, so Flow and the stroke's Strength apply to them as to moving dabs.
	 */
	class FMeshPaintAirbrush
	{
	public:
		static constexpr double MaxSecondsPerCall = 0.25;

		/** Dabs per second held still: those of a brush moving one radius per second, with the spacing as a fraction of the radius. Clamped like the Spacing setting. */
		static double GetDabsPerSecond(const float InDabSpacingFraction)
		{
			return 1.0 / FMath::Clamp((double)InDabSpacingFraction, 0.05, 2.0);
		}

		/** Restarts the wait. Call when a stroke starts. */
		void Reset()
		{
			SecondsSinceLastDab = 0.0;
		}

		/** A movement dab was placed, the next airbrush dab waits a full interval. */
		void NotifyDabPlaced()
		{
			SecondsSinceLastDab = 0.0;
		}

		/** Appends a copy of InCursorDab for every full 1 / InDabsPerSecond held still. Unset InCursorDab (off the surface) adds none and restarts the wait. */
		void AddTime(const double InDeltaSeconds, const double InDabsPerSecond, TOptional<FMeshPaintDab> const& InCursorDab, TArray<FMeshPaintDab>& InOutDabs)
		{
			if (!InCursorDab.IsSet())
			{
				SecondsSinceLastDab = 0.0;
				return;
			}

			const double Interval = 1.0 / FMath::Max(InDabsPerSecond, UE_DOUBLE_SMALL_NUMBER);
			// Sums of tick times drift below an exact multiple of the interval.
			const double Tolerance = 1.e-6;
			// An editor hitch counts as a quarter of a second at most, so it does not dump a burst of paint.
			SecondsSinceLastDab += FMath::Clamp(InDeltaSeconds, 0.0, MaxSecondsPerCall);
			while (SecondsSinceLastDab >= Interval - Tolerance)
			{
				InOutDabs.Add(InCursorDab.GetValue());
				SecondsSinceLastDab = FMath::Max(SecondsSinceLastDab - Interval, 0.0);
			}
		}

	private:
		double SecondsSinceLastDab = 0.0;
	};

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
