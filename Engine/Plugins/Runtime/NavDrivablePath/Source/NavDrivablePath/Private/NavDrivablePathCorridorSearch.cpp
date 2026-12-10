// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathCorridorSearch.h"
#include "CoreGlobals.h"
#include "Math/NumericLimits.h"
#include "Misc/AssertionMacros.h"
#include "NavDrivablePathModule.h"
#include "NavMesh/RecastNavMesh.h"

#if WITH_RECAST
#include "Detour/DetourNavMesh.h"
#include "GraphAStar.h"
#include "Navigation/RecastGraphAStar.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastQueryFilter.h"
#endif // WITH_RECAST

namespace UE::NavDrivablePath
{
#if WITH_RECAST
	namespace
	{
		/**
		 * FGraphAStar's neighbor count fallback calls TGraph::GetNeighbourCount, which FRecastGraphWrapper lacks, so the
		 * engine's own FRecastAStar does not instantiate. NO_COUNT selects the stop-at-first-invalid-neighbor protocol.
		 */
		struct FUncountedRecastGraph : FRecastGraphWrapper
		{
			int32 GetNeighbourCount(const dtPolyRef NodeRef) const
			{
				return NO_COUNT;
			}
		};

		using FCorridorAStar = FGraphAStar<FUncountedRecastGraph, FRecastGraphPolicy, FRecastAStarSearchNode>;

		/** The engine's recast A* filter plus a list of crossings it refuses. FGraphAStar dispatches to these methods statically. */
		struct FExcludedPortalFilter : FRecastGraphAStarFilter
		{
			using Super = FRecastGraphAStarFilter;

			/** The retry ignores the original request's cost limit: a longer detour is the point. */
			FExcludedPortalFilter(FRecastGraphWrapper& InWrapper
				, const FRecastQueryFilter& InFilter
				, const uint32 InMaxSearchNodes
				, const UObject* InOwner
				, const TConstArrayView<FExcludedPortal> InExcludedPortals)
				: Super(InWrapper, InFilter, InMaxSearchNodes, TNumericLimits<FVector::FReal>::Max(), InOwner)
				, ExcludedPortals(InExcludedPortals)
			{
			}

			bool IsTraversalAllowed(const dtPolyRef& NodeA, const FRecastNeighbour& NodeB) const
			{
				if (!Super::IsTraversalAllowed(NodeA, NodeB))
				{
					return false;
				}

				for (const FExcludedPortal& Portal : ExcludedPortals)
				{
					const bool bCrossedFromA = Portal.PolyA == NodeA && Portal.PolyB == NodeB.NodeRef;
					const bool bCrossedFromB = Portal.PolyB == NodeA && Portal.PolyA == NodeB.NodeRef;
					if (bCrossedFromA || bCrossedFromB)
					{
						return false;
					}
				}

				return true;
			}

			/** A corridor that stops short of the goal is no use to the retry stage. */
			bool WantsPartialSolution() const
			{
				return false;
			}

			TConstArrayView<FExcludedPortal> ExcludedPortals;
		};
	}
#endif // WITH_RECAST

	bool FCorridorSearch::FindCorridor(const ARecastNavMesh& NavMesh
		, const FNavLocation& Start
		, const FNavLocation& Goal
		, const TConstArrayView<FExcludedPortal> ExcludedPortals
		, const FSharedConstNavQueryFilter& Filter
		, const UObject* const Querier
		, TArray<NavNodeRef>& OutCorridor)
	{
		check(IsInGameThread());
		OutCorridor.Reset();
		if (Start.NodeRef == INVALID_NAVNODEREF || Goal.NodeRef == INVALID_NAVNODEREF)
		{
			return false;
		}

#if WITH_RECAST
		// FRecastGraphWrapper::Initialize asserts on a navmesh without Detour data, and the search nodes read the tiles of their refs unchecked.
		const dtNavMesh* const DetourMesh = NavMesh.GetRecastMesh();
		if (DetourMesh == nullptr || !DetourMesh->isValidPolyRef(Start.NodeRef) || !DetourMesh->isValidPolyRef(Goal.NodeRef))
		{
			return false;
		}

		const FRecastQueryFilter* const RecastFilter = Filter.IsValid()
			? static_cast<const FRecastQueryFilter*>(Filter->GetImplementation())
			: nullptr;
		if (RecastFilter == nullptr)
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Corridor search on '%ls' has no query filter implementation; the retry stage is skipped."
				, *NavMesh.GetName());
			return false;
		}

		FUncountedRecastGraph Wrapper;
		Wrapper.Initialize(&NavMesh);
		const FExcludedPortalFilter AStarFilter(Wrapper, *RecastFilter, Filter->GetMaxSearchNodes(), Querier, ExcludedPortals);
		FCorridorAStar AStar(Wrapper);

		// The heuristic reads the goal node's cached tile and polygon, so both ends are resolved before the search.
		const FRecastAStarSearchNode StartNode(Start.NodeRef, Unreal2RecastPoint(Start.Location));
		StartNode.Initialize(Wrapper);
		const FRecastAStarSearchNode GoalNode(Goal.NodeRef, Unreal2RecastPoint(Goal.Location));
		GoalNode.Initialize(Wrapper);

		TArray<NavNodeRef> Corridor;
		if (AStar.FindPath(StartNode, GoalNode, AStarFilter, Corridor) != EGraphAStarResult::SearchSuccess)
		{
			return false;
		}

		OutCorridor = MoveTemp(Corridor);
		return true;
#else
		return false;
#endif // WITH_RECAST
	}

	bool FCorridorSearch::FindFirstLinkCrossing(const ARecastNavMesh* const NavMesh
		, const TConstArrayView<NavNodeRef> Corridor
		, FExcludedPortal& OutCrossing)
	{
		if (NavMesh == nullptr)
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Link crossing search has no navmesh; the corridor keeps its links.");
			return false;
		}

#if WITH_RECAST
		FVector LinkStart;
		FVector LinkEnd;
		for (int32 Index = 1; Index < Corridor.Num(); ++Index)
		{
			if (NavMesh->GetLinkEndPoints(Corridor[Index], LinkStart, LinkEnd))
			{
				OutCrossing.PolyA = Corridor[Index - 1];
				OutCrossing.PolyB = Corridor[Index];
				return true;
			}
		}
#endif // WITH_RECAST

		return false;
	}
}
