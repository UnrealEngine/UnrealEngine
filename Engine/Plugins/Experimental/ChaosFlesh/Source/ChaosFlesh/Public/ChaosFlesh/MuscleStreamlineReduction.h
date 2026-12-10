// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "UObject/NameTypes.h"

struct FManagedArrayCollection;

namespace ChaosFlesh
{
	/** Per streamline weight in the muscle streamline group: the number of original streamlines a kept streamline stands for. Absent means 1. */
	CHAOSFLESH_API extern const FName MuscleStreamlineWeightAttribute;

	struct FMuscleStreamlineReductionParams
	{
		/** Streamlines whose first point is farther than this from an origin vertex, or whose last point is farther from an insertion vertex, are dropped (cm). */
		float MaxEndGap = 1.f;
		/** Streamlines are merged only when both end points are within this distance of the cluster representative's (cm). */
		float EndPointTolerance = 1.f;
		/** Streamlines are merged only when both end directions are within this angle of the representative's (degrees). */
		float EndDirectionTolerance = 15.f;
		/** Streamlines are merged only when their rest length differs from the representative's by at most this fraction. */
		float RestLengthTolerance = 0.1f;
		/** At most this many streamlines per muscle (0 = no cap): the tolerances widen for muscles above it. Separate origin/insertion patches still never merge. */
		int32 MaxStreamlinesPerMuscle = 0;
	};

	struct FMuscleStreamlineReductionStats
	{
		int32 NumInput = 0;
		int32 NumDisconnected = 0;
		int32 NumKept = 0;
		/** Muscles that would have lost every streamline to the end gap test; their connected test is skipped. */
		int32 NumMusclesKeptUnfiltered = 0;
	};

	/**
	 * Extends each streamline at both ends along the fiber field (per tetrahedron FiberDirection) until it leaves the tetrahedral mesh, so it runs
	 * from the muscle surface to the muscle surface. An extension is kept only when it exits within MaxEndGap of an origin (start) or insertion (end)
	 * vertex of the streamline's muscle. Rest lengths are recomputed. Returns the number of extended ends.
	 */
	CHAOSFLESH_API int32 ExtendStreamlineEndsToSurface(FManagedArrayCollection& Collection, TConstArrayView<int32> OriginIndices, TConstArrayView<int32> InsertionIndices, float MaxEndGap);

	/**
	 * Adds streamlines seeded at the insertion: one per tetrahedron touching an insertion vertex, traced along the fiber field to the muscle surface
	 * in both directions, so thin insertions (e.g. a tendon sheet) are reached even when no origin-seeded streamline ends there. Kept only when they
	 * end within MaxEndGap of an origin and an insertion vertex of their muscle. Returns the number of added streamlines.
	 */
	CHAOSFLESH_API int32 AddInsertionSeededStreamlines(FManagedArrayCollection& Collection, TConstArrayView<int32> OriginIndices, TConstArrayView<int32> InsertionIndices, float MaxEndGap);

	/**
	 * Resamples streamlines longer than NumPointsPerLine (at least 4) to that many points: both end points and their neighbors are kept for the end
	 * directions, the remaining points are spread evenly in between for the length. Rest lengths are recomputed.
	 */
	CHAOSFLESH_API void ResampleStreamlines(FManagedArrayCollection& Collection, int32 NumPointsPerLine);

	/**
	 * Removes streamlines shorter than MinLengthRatio times the median rest length of their muscle's streamlines, e.g. lines that end on a stray
	 * insertion vertex next to the origin. Keeps MuscleStreamlineWeightAttribute aligned when present. Returns the number of removed streamlines.
	 */
	CHAOSFLESH_API int32 RemoveShortStreamlines(FManagedArrayCollection& Collection, float MinLengthRatio);

	/** Keeps only the surface vertices (vertices of tetrahedron faces that belong to a single tetrahedron) of Indices. */
	CHAOSFLESH_API TArray<int32> FilterSurfaceVertices(const FManagedArrayCollection& Collection, TConstArrayView<int32> Indices);

	/**
	 * Reduces the muscle streamlines stored by FMuscleActivationFacade::BuildStreamlines in place. Drops streamlines that do not run from an origin
	 * vertex to an insertion vertex, then clusters each muscle's streamlines by rest geometry (end points, end directions, rest length) without merging
	 * across separate origin or insertion patches (connected vertex sets), keeps the most central streamline of each cluster and writes its member
	 * count to MuscleStreamlineWeightAttribute. Torque only depends on end points, end directions and length, so merged streamlines act alike in every pose.
	 */
	CHAOSFLESH_API FMuscleStreamlineReductionStats ReduceMuscleStreamlines(
		FManagedArrayCollection& Collection,
		TConstArrayView<int32> OriginIndices,
		TConstArrayView<int32> InsertionIndices,
		const FMuscleStreamlineReductionParams& Params);
}
