// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathTypes.h"

#define UE_API NAVDRIVABLEPATH_API

namespace UE::NavDrivablePath
{
	struct FPolygonFreeSpace;

	/**
	 * Plans an arc path from a string-pulled route: one turning circle per route corner, joined to its neighbors by common tangents
	 * or Dubins words, a circle shrunk or its corner dropped when no chain fits. Runs on the calling thread and keeps nothing between
	 * Plan calls but the stats.
	 */
	class FCornerArcPlanner final
	{
	public:
		/** Counters of one Plan call; Add sums calls. */
		struct FStats
		{
			int32 NumCorners = 0;
			/** Repair rounds run, 1 when the first chains already fit; the slope re-run adds its rounds. */
			int32 NumRounds = 0;
			/** Chains dropped because two consecutive circles had no common tangent and no Dubins word inside the free space. */
			int32 NumJoinFailures = 0;
			/** Chains dropped because a corner arc swept more than its turn plus a half turn. */
			int32 NumLoopFailures = 0;
			/** Chains dropped because a primitive left the free space. */
			int32 NumContainmentFailures = 0;
			/** Corners dropped from the route because their circle could not be joined to a neighbor's, which then turns for both. */
			int32 NumCornersDropped = 0;
			/** Runs that ended because every corner blamed in a round was already at GetCornerArcMinRadiusFraction() of the radius. */
			int32 NumRadiusFloorFailures = 0;
			/** Dubins word searches inside the free space between two circles with no common tangent, found or not. */
			int32 NumSolves = 0;
			/** Dubins words that joined two circles in a chain, in every chain built. */
			int32 NumJoins = 0;

			void Add(const FStats& Other)
			{
				NumCorners += Other.NumCorners;
				NumRounds += Other.NumRounds;
				NumJoinFailures += Other.NumJoinFailures;
				NumLoopFailures += Other.NumLoopFailures;
				NumContainmentFailures += Other.NumContainmentFailures;
				NumCornersDropped += Other.NumCornersDropped;
				NumRadiusFloorFailures += Other.NumRadiusFloorFailures;
				NumSolves += Other.NumSolves;
				NumJoins += Other.NumJoins;
			}
		};

		/**
		 * Reads MinTurnRadius and GetCornerArcMinRadiusFraction() from InParams, so no returned arc is tighter than that fraction of the radius.
		 * InFreeSpace judges containment and answers the slope.
		 */
		UE_API FCornerArcPlanner(const FPolygonFreeSpace& InFreeSpace, const FNavDrivablePathPlanParams& InParams);

		/**
		 * Builds the chains along Route, which needs MinRoutePointCount distinct points, from Start to Goal, and resets GetStats(). True
		 * with a path inside the free space at the slope-corrected radius (FPolygonFreeSpace::GetSlopeCorrectedRadius); false, OutPath
		 * then scratch, when no chain fits or MinTurnRadius is not positive, which logs a warning.
		 */
		UE_API bool Plan(TConstArrayView<FVector2D> Route, const FDirectedLocation2D& Start, const FDirectedLocation2D& Goal, FArcPath& OutPath);

		const FStats& GetStats() const
		{
			return Stats;
		}

	private:
		/** Writes the shortest chain inside the free space at Radius after the drop and shrink repairs; false when none fits. */
		bool BuildBestChain(TConstArrayView<FVector2D> Route
			, const FDirectedLocation2D& Start
			, const FDirectedLocation2D& Goal
			, double Radius
			, FArcPath& OutPath);

		/** Both must outlive the planner. */
		const FPolygonFreeSpace& FreeSpace;
		const FNavDrivablePathPlanParams& Params;
		FStats Stats;
	};
}

#undef UE_API
