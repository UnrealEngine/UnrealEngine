// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavMesh/PImplRecastNavMesh.h"

#if WITH_RECAST

#include "AI/Navigation/NavQueryFilter.h"
#include "Containers/Array.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Math/Vector.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastQueryFilter.h"

// Inside an AutoRTFM transaction, AutoRTFM records every memory write so an abort can undo it, and for Detour's A* that dominates
// the cost of FindPath. Eligible queries in closed code run Detour in AutoRTFM::Open on a scratch query that only open code writes.
namespace UE::NavMesh::Private
{
	/** True if FindPath may run Detour in AutoRTFM::Open for this filter. Call it in closed code. */
	bool CanSolveNonTransactionally(const FNavigationQueryFilter& QueryFilter, const FRecastQueryFilter& FilterImplementation);

	/** String-pulls PathCorridor into OutResult. Every FindPath string pull, in the transaction or in the open, goes through this. */
	dtStatus FindStraightPathInCorridor(const dtNavMeshQuery& Query, const FVector& RecastStartPos, const FVector& RecastEndPos,
		const TArray<NavNodeRef>& PathCorridor, const FVector::FReal HeightTolerance, dtQueryResult& OutResult);

	// The real link filter runs UObject code, which must not run in the open, and no link filter would allow every link.
	// Eligible filters exclude nav links, so Detour should never call this. If it does, FindPath runs the normal solve instead.
	struct FLinkFilterTripwire : public dtQuerySpecialLinkFilter
	{
		virtual bool isLinkAllowed(const unsigned long long int UserId) const override
		{
			bReachedNavLink = true;

			return true;
		}

		mutable bool bReachedNavLink = false;
	};
}

// Built in the transaction, so the open code only reads it.
struct FPImplRecastNavMesh::FNonTransactionalSolveInput
{
	FNonTransactionalSolveInput(const dtNavMesh& InNavMesh, const dtQueryFilter& InFilter, const TArray<NavNodeRef>& InPathCorridor,
		const FVector& StartLoc, const FVector& EndLoc, const FVector& QueryExtent,
		const FVector::FReal InCostLimit, const int32 InMaxSearchNodes, const bool bInRequireNavigableEndLocation)
		: NavMesh(InNavMesh)
		, Filter(InFilter)
		, PathCorridor(InPathCorridor)
		, RecastStartToProject(Unreal2RecastPoint(StartLoc))
		, RecastEndToProject(Unreal2RecastPoint(EndLoc))
		, Extent{ QueryExtent.X, QueryExtent.Z, QueryExtent.Y }
		, CostLimit(InCostLimit)
		, MaxSearchNodes(InMaxSearchNodes)
		, bRequireNavigableEndLocation(bInRequireNavigableEndLocation)
	{
	}

	const dtNavMesh& NavMesh;
	const dtQueryFilter& Filter;
	const TArray<NavNodeRef>& PathCorridor;
	const FVector RecastStartToProject;
	const FVector RecastEndToProject;
	const FVector::FReal Extent[3];
	const FVector::FReal CostLimit;
	const int32 MaxSearchNodes;
	const bool bRequireNavigableEndLocation;
};

// Only code in AutoRTFM::Open writes the scratch, and every method that writes it opens by itself. Transactional code only reads it.
struct FPImplRecastNavMesh::FNonTransactionalNavQuery
{
	dtNavMeshQuery Query;
	dtQueryResult PathResult;
	dtQueryResult StringPullResult;
	UE::NavMesh::Private::FLinkFilterTripwire NavLinkTripwire;
	const dtNavMesh* NavMesh = nullptr;
	const TArray<NavNodeRef>* PathCorridor = nullptr;
	FVector RecastStart = FVector::ZeroVector;
	FVector RecastEnd = FVector::ZeroVector;
	dtPolyRef StartPoly = INVALID_NAVNODEREF;
	dtPolyRef EndPoly = INVALID_NAVNODEREF;
	dtStatus FindPathStatus = 0;
	bool bProjectedStartAndEnd = false;
	bool bLeased = false;

	/** Leases the scratch, creating it when Existing is null, and solves Input. Returns null if an outer FindPath holds the lease. */
	static FNonTransactionalNavQuery* LeaseAndSolve(FNonTransactionalNavQuery* Existing, const FNonTransactionalSolveInput& Input);

	/** True while the FindPath that solved InPathCorridor holds the lease, so a nested normal solve never reads its results. */
	bool IsLeasedFor(const dtNavMesh* InNavMesh, const TArray<NavNodeRef>& InPathCorridor) const
	{
		return bLeased && NavMesh == InNavMesh && PathCorridor == &InPathCorridor;
	}

	/** String-pulls the leased corridor into StringPullResult. String pulling only reads the navmesh, so the A* query needs no new init. */
	dtStatus FindStraightPath(const FVector& RecastStartPos, const FVector& RecastEndPos, const FVector::FReal HeightTolerance);

	/** Ends the lease. Call it in the transaction once the results are read. */
	void Release();

private:
	void Solve(const FNonTransactionalSolveInput& Input);
	void ClearLease();
};

#endif // WITH_RECAST
