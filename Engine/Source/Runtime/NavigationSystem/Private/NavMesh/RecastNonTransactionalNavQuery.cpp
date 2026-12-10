// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/RecastNonTransactionalNavQuery.h"

#if WITH_RECAST

#include "AutoRTFM.h"
#include "HAL/IConsoleManager.h"
#include "NavMesh/RecastNavMesh.h"

namespace UE::NavMesh::Private
{
	static bool bAllowAutoRTFMOpenFindPath = true;
	static FAutoConsoleVariableRef CVarAllowAutoRTFMOpenFindPath(
		TEXT("ai.nav.AllowAutoRTFMOpenFindPath"), bAllowAutoRTFMOpenFindPath,
		TEXT("If false, FindPath inside an AutoRTFM transaction runs Detour in the transaction instead of in AutoRTFM::Open."),
		ECVF_Default);

	// A non-virtual filter runs no subclass code, and a filter that excludes nav links never reaches the link filter.
	// dtNavMeshQuery::init with 0 nodes keeps the query's current node pool, and a new scratch query has none.
	bool CanSolveNonTransactionally(const FNavigationQueryFilter& QueryFilter, const FRecastQueryFilter& FilterImplementation)
	{
		const uint16 NavLinkFlag = ARecastNavMesh::GetNavLinkFlag();

		return IsInGameThread() && bAllowAutoRTFMOpenFindPath
			&& QueryFilter.GetMaxSearchNodes() > 0 && !FilterImplementation.getIsVirtual()
			&& NavLinkFlag != 0 && (FilterImplementation.getExcludeFlags() & NavLinkFlag) != 0;
	}

	dtStatus FindStraightPathInCorridor(const dtNavMeshQuery& Query, const FVector& RecastStartPos, const FVector& RecastEndPos,
		const TArray<NavNodeRef>& PathCorridor, const FVector::FReal HeightTolerance, dtQueryResult& OutResult)
	{
		// String pulling only reasons in 2D, so ask Detour for the extra crossings needed to keep the path
		const int32 StringPullOptions = DT_STRAIGHTPATH_AREA_CROSSINGS | (HeightTolerance > 0 ? DT_STRAIGHTPATH_HEIGHT_CROSSINGS : 0);
		return Query.findStraightPath(&RecastStartPos.X, &RecastEndPos.X, PathCorridor.GetData(), PathCorridor.Num(),
			OutResult, StringPullOptions, HeightTolerance);
	}
}

FPImplRecastNavMesh::FNonTransactionalNavQuery* FPImplRecastNavMesh::FNonTransactionalNavQuery::LeaseAndSolve(
	FNonTransactionalNavQuery* Existing, const FNonTransactionalSolveInput& Input)
{
	return AutoRTFM::Open([Existing, &Input]() -> FNonTransactionalNavQuery*
	{
		FNonTransactionalNavQuery* LeasedQuery = Existing;
		if (LeasedQuery == nullptr)
		{
			// The caller stores the new pointer in the transaction, so an abort drops it and must free it.
			LeasedQuery = new FNonTransactionalNavQuery();
			AutoRTFM::OnAbort<AutoRTFM::EOpenBehavior::SameAsClosed>([LeasedQuery]()
			{
				delete LeasedQuery;
			});
		}
		else if (LeasedQuery->bLeased)
		{
			return nullptr;
		}

		LeasedQuery->Solve(Input);

		return LeasedQuery;
	});
}

dtStatus FPImplRecastNavMesh::FNonTransactionalNavQuery::FindStraightPath(const FVector& RecastStartPos, const FVector& RecastEndPos,
	const FVector::FReal HeightTolerance)
{
	return AutoRTFM::Open([this, &RecastStartPos, &RecastEndPos, HeightTolerance]()
	{
		StringPullResult.reserve(0);

		return UE::NavMesh::Private::FindStraightPathInCorridor(Query, RecastStartPos, RecastEndPos, *PathCorridor, HeightTolerance,
			StringPullResult);
	});
}

void FPImplRecastNavMesh::FNonTransactionalNavQuery::Release()
{
	AutoRTFM::Open([this]()
	{
		ClearLease();
	});
	AutoRTFM::PopOnAbortHandler(this);
}

void FPImplRecastNavMesh::FNonTransactionalNavQuery::Solve(const FNonTransactionalSolveInput& Input)
{
	bLeased = true;
	// An abort skips Release, so this handler clears the lease instead.
	AutoRTFM::PushOnAbortHandler<AutoRTFM::EOpenBehavior::SameAsClosed>(this, [this]()
	{
		ClearLease();
	});

	NavMesh = &Input.NavMesh;
	PathCorridor = &Input.PathCorridor;
	bProjectedStartAndEnd = false;
	NavLinkTripwire.bReachedNavLink = false;
	PathResult.reserve(0);
	StringPullResult.reserve(0);

	Query.init(&Input.NavMesh, Input.MaxSearchNodes, &NavLinkTripwire);
	Query.setRequireNavigableEndLocation(Input.bRequireNavigableEndLocation);

	StartPoly = INVALID_NAVNODEREF;
	Query.findNearestPoly(&Input.RecastStartToProject.X, Input.Extent, &Input.Filter, &StartPoly, &RecastStart.X);
	if (StartPoly == INVALID_NAVNODEREF)
	{
		return;
	}

	EndPoly = INVALID_NAVNODEREF;
	Query.findNearestPoly(&Input.RecastEndToProject.X, Input.Extent, &Input.Filter, &EndPoly, &RecastEnd.X);
	if (EndPoly == INVALID_NAVNODEREF)
	{
		if (Input.bRequireNavigableEndLocation)
		{
			return;
		}

		dtVcopy(&RecastEnd.X, &Input.RecastEndToProject.X);
	}

	bProjectedStartAndEnd = true;
	FindPathStatus = Query.findPath(StartPoly, EndPoly, &RecastStart.X, &RecastEnd.X, Input.CostLimit, &Input.Filter, PathResult, 0);
}

void FPImplRecastNavMesh::FNonTransactionalNavQuery::ClearLease()
{
	bLeased = false;
	NavMesh = nullptr;
	PathCorridor = nullptr;
}

#endif // WITH_RECAST
