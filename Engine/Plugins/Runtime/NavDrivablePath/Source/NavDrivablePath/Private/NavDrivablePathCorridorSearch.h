// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "AI/Navigation/NavQueryFilter.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"

class ARecastNavMesh;
class UObject;

namespace UE::NavDrivablePath
{
	/** A crossing between two navmesh polygons the corridor search must not use; the order of the two does not matter. */
	struct FExcludedPortal
	{
		NavNodeRef PolyA = INVALID_NAVNODEREF;
		NavNodeRef PolyB = INVALID_NAVNODEREF;

		bool operator==(const FExcludedPortal& Other) const
		{
			return (PolyA == Other.PolyA && PolyB == Other.PolyB) || (PolyA == Other.PolyB && PolyB == Other.PolyA);
		}
	};

	/**
	 * The navmesh polygon search run again with crossings excluded, for the retry stage. Runs FGraphAStar over the
	 * engine's Recast graph wrapper with the given query filter. Game thread only: the filter reads the navigation system.
	 */
	struct FCorridorSearch
	{
		/**
		 * OutCorridor runs from Start.NodeRef to Goal.NodeRef and crosses no excluded portal; the locations seed the search
		 * positions. Both refs must be live polygons of NavMesh, whose tiles the search reads without checking, and Filter
		 * must be valid. Fails when no such corridor exists or Recast is compiled out.
		 */
		static bool FindCorridor(const ARecastNavMesh& NavMesh
			, const FNavLocation& Start
			, const FNavLocation& Goal
			, TConstArrayView<FExcludedPortal> ExcludedPortals
			, const FSharedConstNavQueryFilter& Filter
			, const UObject* Querier
			, TArray<NavNodeRef>& OutCorridor);

		/**
		 * Finds the crossing into the first off-mesh link of the corridor, for the next search to exclude. False when the corridor has no
		 * link; a null NavMesh logs a warning and returns false.
		 */
		static bool FindFirstLinkCrossing(const ARecastNavMesh* NavMesh, TConstArrayView<NavNodeRef> Corridor, FExcludedPortal& OutCrossing);
	};
}
