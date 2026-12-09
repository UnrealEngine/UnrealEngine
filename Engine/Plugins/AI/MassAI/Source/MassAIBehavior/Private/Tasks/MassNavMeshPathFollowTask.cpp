// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tasks/MassNavMeshPathfollowTask.h"

#include "MassActorSubsystem.h"
#include "MassAIBehaviorTypes.h"
#include "MassBehaviorSettings.h"
#include "MassCommonFragments.h"
#include "Mass/CommandBuffer.h"
#include "Mass/Debugger.h"
#include "Mass/EntityManager.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshCustomNavLinkUtils.h"
#include "MassNavMeshNavigationUtils.h"
#include "MassNavMeshPathQueryUtils.h"
#include "MassSignalSubsystem.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"
#include "NavCorridor.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "NavLinkCustomInterface.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "StateTreeLinker.h"
#include "Translators/MassTransformHeightAboveFeetFragment.h"

/**
 * Path query the path follow task queues on the game thread, see FMassNavMeshPathFollowTask::RequestPath. The command sets the fields below
 * TargetLocation while Mass flushes its commands, which no processor runs alongside, so the task reads them after it is woken up.
 */
struct FMassNavMeshPendingPathQuery
{
	TWeakObjectPtr<const ANavigationData> NavData;
	/** Target the path is found to, which the path is followed with, whatever the task's target has become meanwhile. */
	FMassTargetLocation TargetLocation;
	FPathFindingResult Result = FPathFindingResult(ENavigationQueryResult::Error);
	FSharedConstNavQueryFilter QueryFilter;
	/** Sections and corridor of Result's path, built there too, as finding a corridor's walls runs the filter as well. */
	TArray<FMassNavMeshPathSection> Sections;
	TSharedPtr<FNavCorridor> Corridor;
	bool bDone = false;
};

namespace UE::MassBehavior::Private
{
	void AddWalkSection(const FNavigationPath& NavPath, const int32 StartPathPointIndex, const int32 EndPathPointIndex,
						const FSharedConstNavQueryFilter& NavQueryFilter, const FNavCorridorParams& CorridorParams,
						const float OffsetCornersFromBoundaries, FMassNavMeshCachedPathFragment& CachedPathFragment)
	{
		// Consecutive nav links leave no navmesh to walk between them.
		if (EndPathPointIndex <= StartPathPointIndex)
		{
			return;
		}

		FMassNavMeshPathSection& Section = CachedPathFragment.Sections.AddDefaulted_GetRef();
		Section.StartPathPointIndex = StartPathPointIndex;
		Section.EndPathPointIndex = EndPathPointIndex;

		FNavCorridor SectionCorridor;
		const TConstArrayView<FNavPathPoint> SectionPathPoints = MakeConstArrayView(NavPath.GetPathPoints())
			.Slice(StartPathPointIndex, EndPathPointIndex - StartPathPointIndex + 1);
		SectionCorridor.BuildFromPathPoints(NavPath, SectionPathPoints, StartPathPointIndex, NavQueryFilter, CorridorParams);

		if (OffsetCornersFromBoundaries > 0.f)
		{
			SectionCorridor.OffsetPathLocationsFromWalls(OffsetCornersFromBoundaries);
		}

		UE::MassNavigation::AppendSectionPortals(*CachedPathFragment.Corridor, SectionCorridor.Portals, Section,
			/*bStartsAtPreviousSectionEnd*/CachedPathFragment.Sections.Num() > 1);
	}

	void AddNavLinkSection(const FNavigationPath& NavPath, const ANavigationData& NavData, const int32 LinkStartPathPointIndex,
		const float CorridorWidth, FMassNavMeshCachedPathFragment& CachedPathFragment)
	{
		const FNavPathPoint& LinkStart = NavPath.GetPathPoints()[LinkStartPathPointIndex];
		const FNavPathPoint& LinkEnd = NavPath.GetPathPoints()[LinkStartPathPointIndex + 1];

		FMassNavMeshPathSection& Section = CachedPathFragment.Sections.AddDefaulted_GetRef();
		Section.StartPathPointIndex = LinkStartPathPointIndex;
		Section.EndPathPointIndex = LinkStartPathPointIndex + 1;
		Section.CustomNavLinkId = LinkStart.CustomNavLinkId;
		Section.bIsNavLink = true;
		Section.LinkStart = LinkStart;
		Section.LinkEnd = LinkEnd;

		UE::MassNavigation::SetNavLinkArea(Section, &NavData);

		// A vertical link (ladder, straight drop) has no horizontal direction, so orient its lane along the path around it instead.
		const TArray<FNavPathPoint>& PathPoints = NavPath.GetPathPoints();
		FVector LinkDirection = (LinkEnd.Location - LinkStart.Location).GetSafeNormal2D();
		if (LinkDirection.IsNearlyZero() && LinkStartPathPointIndex > 0)
		{
			LinkDirection = (LinkStart.Location - PathPoints[LinkStartPathPointIndex - 1].Location).GetSafeNormal2D();
		}
		if (LinkDirection.IsNearlyZero() && PathPoints.IsValidIndex(LinkStartPathPointIndex + 2))
		{
			LinkDirection = (PathPoints[LinkStartPathPointIndex + 2].Location - LinkEnd.Location).GetSafeNormal2D();
		}
		if (LinkDirection.IsNearlyZero())
		{
			LinkDirection = FVector::ForwardVector;
		}

		// There is no navmesh to find boundaries on, so the corridor is a straight lane between the link ends.
		// The lane keeps the regular corridor width so that boundary avoidance does not see walls on top of the path.
		const FVector LinkLeft = FVector::CrossProduct(LinkDirection, FVector::UpVector) * (CorridorWidth * 0.5f);
		FNavCorridorPortal LinkPortals[2];
		for (int32 PointOffset = 0; PointOffset < 2; PointOffset++)
		{
			const FVector& Location = NavPath.GetPathPoints()[LinkStartPathPointIndex + PointOffset].Location;
			FNavCorridorPortal& Portal = LinkPortals[PointOffset];
			Portal.Left = Location + LinkLeft;
			Portal.Right = Location - LinkLeft;
			Portal.Location = Location;
			Portal.PathPointIndex = (int16)(LinkStartPathPointIndex + PointOffset);
			Portal.bIsPathCorner = true;
		}

		UE::MassNavigation::AppendSectionPortals(*CachedPathFragment.Corridor, LinkPortals, Section,
			/*bStartsAtPreviousSectionEnd*/CachedPathFragment.Sections.Num() > 1);
	}

	/**
	 * Like FNavigationPath::RemoveOverlappingPoints, but never removes either end of a nav link. The ends of a short vertical link can be
	 * closer than the tolerance, and losing the flagged start would turn the link into a walk, while losing its end would move where it lands.
	 */
	void RemoveOverlappingPointsKeepingNavLinks(FNavigationPath& NavPath, const FVector& Tolerance, const float EndReachedDistance)
	{
		TArray<FNavPathPoint>& PathPoints = NavPath.GetPathPoints();
		for (int32 PathPointIndex = 0; PathPointIndex + 1 < PathPoints.Num();)
		{
			const FVector Delta = (PathPoints[PathPointIndex + 1].Location - PathPoints[PathPointIndex].Location).GetAbs();
			const bool bSameLocation = Delta.X <= Tolerance.X && Delta.Y <= Tolerance.Y && Delta.Z <= Tolerance.Z;
			const bool bIsLinkStart = FNavMeshNodeFlags(PathPoints[PathPointIndex].Flags).IsNavLink();
			const bool bIsLinkEnd = PathPointIndex > 0 && FNavMeshNodeFlags(PathPoints[PathPointIndex - 1].Flags).IsNavLink();
			// Next to a link end, drop the point after it instead, unless it starts another link. Where a link starts at the end of another,
			// the point after it is the end of that next link, so it stays too. A corridor can't be built through overlapping points, see
			// FNavCorridor::OverlappingPointTolerance, so the destination is dropped too when it is within the end of path distance of the link
			// end in height: the tolerance only lets it be a unit away in 2D, and a link end that ends the path is arrived at in 2D, within
			// at least the end of path distance in height, see UE::MassNavigation::GetUpdatePointReach, so arriving there is arriving at it.
			const int32 NextPathPointIndex = PathPointIndex + 1;
			const bool bNextIsDestination = NextPathPointIndex == PathPoints.Num() - 1;
			// The tolerance allows more height difference than that, so where floors overlap, a point within it can be on another polygon,
			// which the path must still go through, as for a destination further up or down than the end of path distance.
			const bool bCanRemoveNext = !FNavMeshNodeFlags(PathPoints[NextPathPointIndex].Flags).IsNavLink()
				&& (PathPoints[NextPathPointIndex].NodeRef == PathPoints[PathPointIndex].NodeRef
					|| (bNextIsDestination && Delta.Z <= EndReachedDistance));
			if (bSameLocation && !bIsLinkStart && !bIsLinkEnd)
			{
				PathPoints.RemoveAt(PathPointIndex);
			}
			else if (bSameLocation && bIsLinkEnd && !bIsLinkStart && bCanRemoveNext)
			{
				PathPoints.RemoveAt(NextPathPointIndex);
			}
			else
			{
				PathPointIndex++;
			}
		}
	}

	/**
	 * True when a straight move from From to To is clear on the navmesh, starts on From's polygon and ends on To's, and only crosses polygons
	 * of the path's own polygon corridor. The polygons at the ends matter where floors overlap: the ray's start is found by location, so it
	 * can start on another floor the path went through, and stay clear there without getting to To.
	 * Area costs are per polygon, and a navmesh raycast doesn't weigh them, so the straight move is only taken where it and the path between
	 * From and To cross polygons of a single area, where cost goes with distance, and the straight move, being shorter, costs no more.
	 */
	bool IsStraightMoveInPathCorridor(const ARecastNavMesh& NavMesh, const FNavMeshPath& NavMeshPath, const FNavPathPoint& From,
		const FNavPathPoint& To, const FSharedConstNavQueryFilter& NavQueryFilter)
	{
		ARecastNavMesh::FRaycastResult RaycastResult;
		FVector HitLocation;
		if (ARecastNavMesh::NavMeshRaycast(&NavMesh, From.Location, To.Location, HitLocation, NavQueryFilter, /*Querier*/nullptr, RaycastResult)
			|| !RaycastResult.bIsRaycastEndInCorridor
			|| RaycastResult.CorridorPolysCount <= 0
			|| RaycastResult.CorridorPolysCount >= ARecastNavMesh::FRaycastResult::MAX_PATH_CORRIDOR_POLYS
			|| RaycastResult.CorridorPolys[0] != From.NodeRef
			|| RaycastResult.CorridorPolys[RaycastResult.CorridorPolysCount - 1] != To.NodeRef)
		{
			return false;
		}

		const uint32 AreaID = NavMesh.GetPolyAreaID(From.NodeRef);
		for (int32 PolyIndex = 0; PolyIndex < RaycastResult.CorridorPolysCount; PolyIndex++)
		{
			if (!NavMeshPath.PathCorridor.Contains(RaycastResult.CorridorPolys[PolyIndex])
				|| NavMesh.GetPolyAreaID(RaycastResult.CorridorPolys[PolyIndex]) != AreaID)
			{
				return false;
			}
		}

		const int32 FromCorridorIndex = NavMeshPath.PathCorridor.IndexOfByKey(From.NodeRef);
		const int32 ToCorridorIndex = NavMeshPath.PathCorridor.IndexOfByKey(To.NodeRef);
		if (FromCorridorIndex == INDEX_NONE || ToCorridorIndex == INDEX_NONE)
		{
			return false;
		}
		for (int32 CorridorIndex = FMath::Min(FromCorridorIndex, ToCorridorIndex);
			CorridorIndex <= FMath::Max(FromCorridorIndex, ToCorridorIndex); CorridorIndex++)
		{
			if (NavMesh.GetPolyAreaID(NavMeshPath.PathCorridor[CorridorIndex]) != AreaID)
			{
				return false;
			}
		}
		return true;
	}

	/**
	 * A nav link end attaches to the navmesh polygon the link lands on, which can make the path step back to that polygon before
	 * moving on, e.g. link end -> gap edge -> back to the link end. Removes such points where the navmesh allows going straight on.
	 * @return Number of path points removed.
	 */
	int32 RemoveDetoursAfterNavLinks(FNavigationPath& NavPath, const ANavigationData& NavData, const FSharedConstNavQueryFilter& NavQueryFilter)
	{
		TArray<FNavPathPoint>& PathPoints = NavPath.GetPathPoints();
		const int32 NumPathPoints = PathPoints.Num();
		const ARecastNavMesh* NavMesh = Cast<const ARecastNavMesh>(&NavData);
		const FNavMeshPath* NavMeshPath = NavPath.CastPath<FNavMeshPath>();

		for (int32 LinkStartIndex = 0; LinkStartIndex + 3 < PathPoints.Num(); LinkStartIndex++)
		{
			if (!FNavMeshNodeFlags(PathPoints[LinkStartIndex].Flags).IsNavLink())
			{
				continue;
			}

			// When the link lands on the start of another link, the next point is that link's end, not a detour.
			const int32 LinkEndIndex = LinkStartIndex + 1;
			const int32 DetourIndex = LinkEndIndex + 1;
			if (FNavMeshNodeFlags(PathPoints[LinkEndIndex].Flags).IsNavLink() || FNavMeshNodeFlags(PathPoints[DetourIndex].Flags).IsNavLink())
			{
				continue;
			}

			const FVector& LinkStart = PathPoints[LinkStartIndex].Location;
			const FVector& LinkEnd = PathPoints[LinkEndIndex].Location;
			const FVector& AfterDetour = PathPoints[DetourIndex + 1].Location;

			// The tolerance is loose vertically, so the point must also be on the link end's polygon, not on a floor above or below it.
			const FVector LinkEndToAfterDetour = (AfterDetour - LinkEnd).GetAbs();
			const FVector& Tolerance = FNavCorridor::OverlappingPointTolerance;
			const bool bReturnsToLinkEnd = LinkEndToAfterDetour.X <= Tolerance.X
				&& LinkEndToAfterDetour.Y <= Tolerance.Y && LinkEndToAfterDetour.Z <= Tolerance.Z
				&& PathPoints[DetourIndex + 1].NodeRef == PathPoints[LinkEndIndex].NodeRef;
			if (bReturnsToLinkEnd && !FNavMeshNodeFlags(PathPoints[DetourIndex + 1].Flags).IsNavLink())
			{
				// The path comes back to the link end, drop the round trip. When the point it comes back to is the destination, only
				// the detour goes, and overlap removal then drops the destination, which overlaps the link end. Otherwise the path goes on
				// from the link end instead of the point it came back to, which is close but not the same, so that move has to stay in
				// the path's polygons too.
				const bool bReturnsToDestination = DetourIndex + 1 == PathPoints.Num() - 1;
				if (bReturnsToDestination)
				{
					PathPoints.RemoveAt(DetourIndex);
				}
				else if (NavMesh != nullptr && NavMeshPath != nullptr
					&& IsStraightMoveInPathCorridor(*NavMesh, *NavMeshPath, PathPoints[LinkEndIndex], PathPoints[DetourIndex + 2],
						NavQueryFilter))
				{
					PathPoints.RemoveAt(DetourIndex, 2);
				}
				continue;
			}

			// Only a point stepping back toward the link start is a detour. A corner ahead of the link end can be the pathfinder avoiding
			// a costly area, which a navmesh raycast does not account for, and neither does going straight through polygons the
			// pathfinder did not pick, so the straight move has to stay within them, see IsStraightMoveInPathCorridor.
			const bool bStepsBack = FVector::DotProduct((PathPoints[DetourIndex].Location - LinkEnd).GetSafeNormal2D(),
				(LinkEnd - LinkStart).GetSafeNormal2D()) < 0.;
			if (bStepsBack && NavMesh != nullptr && NavMeshPath != nullptr
				&& IsStraightMoveInPathCorridor(*NavMesh, *NavMeshPath, PathPoints[LinkEndIndex], PathPoints[DetourIndex + 1],
					NavQueryFilter))
			{
				PathPoints.RemoveAt(DetourIndex);
			}
		}

		return NumPathPoints - PathPoints.Num();
	}

	/** The custom nav link section not entered yet that starts at PortalIndex of the path corridor, if any. */
	const FMassNavMeshPathSection* FindCustomNavLinkStartingAt(const FMassNavMeshCachedPathFragment& CachedPathFragment, const int32 PortalIndex)
	{
		for (int32 SectionIndex = CachedPathFragment.CurrentSectionIndex + 1; SectionIndex < CachedPathFragment.Sections.Num(); SectionIndex++)
		{
			const FMassNavMeshPathSection& Section = CachedPathFragment.Sections[SectionIndex];
			if (Section.StartPortalIndex > PortalIndex)
			{
				break;
			}
			if (Section.bIsNavLink && Section.CustomNavLinkId != FNavLinkId::Invalid && Section.StartPortalIndex == PortalIndex)
			{
				return &Section;
			}
		}
		return nullptr;
	}

	/** Splits the path of CachedPathFragment into sections at nav links and builds the path corridor out of the corridor of each section. */
	void BuildPathSections(FMassNavMeshCachedPathFragment& CachedPathFragment, const ANavigationData& NavData,
						   const FSharedConstNavQueryFilter& NavQueryFilter, const FNavCorridorParams& CorridorParams,
						   const float OffsetCornersFromBoundaries)
	{
		CachedPathFragment.Sections.Reset();
		CachedPathFragment.Corridor = MakeShared<FNavCorridor>();
		CachedPathFragment.CustomNavLinkReachCheck.Reset();

		const FNavigationPath& NavPath = *CachedPathFragment.NavPath;
		const TArray<FNavPathPoint>& PathPoints = NavPath.GetPathPoints();

		// Detour flags the point where a nav link starts; the segment to the next point crosses the link.
		int32 WalkStartPathPointIndex = 0;
		for (int32 PathPointIndex = 0; PathPointIndex + 1 < PathPoints.Num(); PathPointIndex++)
		{
			if (FNavMeshNodeFlags(PathPoints[PathPointIndex].Flags).IsNavLink())
			{
				AddWalkSection(NavPath, WalkStartPathPointIndex, PathPointIndex, NavQueryFilter, CorridorParams,
					OffsetCornersFromBoundaries, CachedPathFragment);
				AddNavLinkSection(NavPath, NavData, PathPointIndex, CorridorParams.Width, CachedPathFragment);
				WalkStartPathPointIndex = PathPointIndex + 1;
			}
		}
		AddWalkSection(NavPath, WalkStartPathPointIndex, PathPoints.Num() - 1, NavQueryFilter, CorridorParams,
			OffsetCornersFromBoundaries, CachedPathFragment);
	}

	FNavCorridorParams MakeCorridorParams(const FMassNavMeshPathFollowTaskInstanceData& InstanceData)
	{
		FNavCorridorParams CorridorParams;
		CorridorParams.SetFromWidth(InstanceData.CorridorWidth);
		CorridorParams.PathOffsetFromBoundaries = InstanceData.OffsetFromBoundaries;
		return CorridorParams;
	}

	/**
	 * Readies a path found from AgentNavLocation to be followed, before its sections are built.
	 * @return Number of detour points removed.
	 */
	int32 PrepareFoundPath(FNavigationPath& NavPath, const ANavigationData& NavData, const FSharedConstNavQueryFilter& NavQueryFilter,
		const FVector& AgentNavLocation, const float AgentHeight, const float EndDistanceThreshold)
	{
		// Detours are removed first, as removing one can leave points that overlap, which a corridor can't be built through. Detours are
		// found by area only, so with a filter of FilterClass, which can have costs of its own, e.g. per polygon, they are kept.
		const int32 NumRemovedPoints = NavQueryFilter == NavData.GetDefaultQueryFilter()
			? RemoveDetoursAfterNavLinks(NavPath, NavData, NavQueryFilter) : 0;
		RemoveOverlappingPointsKeepingNavLinks(NavPath, FNavCorridor::OverlappingPointTolerance, EndDistanceThreshold);

		// The path starts at the agent's projection on the navmesh, which overlap removal drops when a nav link starts there. Actors still walk
		// to that link start and reach it with the nav link acceptance radius before using the link, so start the path where the agent stands.
		// Likewise, when only the projection is left because the target projects to the same location, start where the agent stands so that
		// it walks back onto the navmesh instead of standing off it. An agent right above or below that point, further than a link start is
		// reached from in height, is not at it either. A custom link start is only ever reached as an update point, so that its own reach
		// condition is asked, unless the agent stands exactly on it.
		TArray<FNavPathPoint>& PathPoints = NavPath.GetPathPoints();
		if ((PathPoints.Num() == 1 || (PathPoints.Num() > 1 && FNavMeshNodeFlags(PathPoints[0].Flags).IsNavLink()))
			&& (FVector::DistSquared2D(PathPoints[0].Location, AgentNavLocation) > 1.
				|| FMath::Abs(PathPoints[0].Location.Z - AgentNavLocation.Z) > 0.5f * AgentHeight
				|| (PathPoints[0].CustomNavLinkId != FNavLinkId::Invalid
					&& FVector::DistSquared(PathPoints[0].Location, AgentNavLocation) > UE_KINDA_SMALL_NUMBER)))
		{
			// A link start belongs to the link's off-mesh polygon, but the agent stands on the polygon the path corridor starts with.
			const FNavMeshPath* NavMeshPath = NavPath.CastPath<FNavMeshPath>();
			const NavNodeRef StartNodeRef = NavMeshPath && !NavMeshPath->PathCorridor.IsEmpty() ? NavMeshPath->PathCorridor[0]
				: PathPoints[0].NodeRef;
			PathPoints.Insert(FNavPathPoint(AgentNavLocation, StartNodeRef), 0);
		}
		return NumRemovedPoints;
	}
} // UE::MassBehavior::Private

bool FMassNavMeshPathFollowTask::Link(FStateTreeLinker& Linker)
{
	Linker.LinkExternalData(TransformHandle);
	Linker.LinkExternalData(MoveTargetHandle);
	Linker.LinkExternalData(AgentRadiusHandle);
	Linker.LinkExternalData(AgentHeightHandle);
	Linker.LinkExternalData(HeightAboveFeetHandle);
	Linker.LinkExternalData(DesiredMovementHandle);
	Linker.LinkExternalData(MovementParamsHandle);
	Linker.LinkExternalData(ActorHandle);
	Linker.LinkExternalData(CachedPathHandle);
	Linker.LinkExternalData(ShortPathHandle);

	return true;
}

void FMassNavMeshPathFollowTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const
{
	Builder.AddReadOnly(TransformHandle);
	Builder.AddReadWrite(MoveTargetHandle);
	Builder.AddReadOnly(AgentRadiusHandle);
	Builder.AddReadOnly(AgentHeightHandle);
	Builder.AddReadOnly(HeightAboveFeetHandle);
	Builder.AddReadOnly(DesiredMovementHandle);
	Builder.AddReadOnly(MovementParamsHandle);
	Builder.AddReadOnly(ActorHandle);
	Builder.AddReadWrite(CachedPathHandle);
	Builder.AddReadWrite(ShortPathHandle);
}

FMassNavMeshPathFollowTask::ERequestPathResult FMassNavMeshPathFollowTask::RequestPath(FStateTreeExecutionContext& Context,
	const FMassTargetLocation& InTargetLocation) const
{
	FMassStateTreeExecutionContext& MassContext = static_cast<FMassStateTreeExecutionContext&>(Context);
	FMassNavMeshPathFollowTaskInstanceData& InstanceData = Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this);
	InstanceData.PendingPathQuery.Reset();

	bool bDisplayDebug = false;
#if WITH_MASSGAMEPLAY_DEBUG
	bDisplayDebug = UE::Mass::Debug::IsDebuggingEntity(MassContext.GetEntity());
#endif // WITH_MASSGAMEPLAY_DEBUG

	const FAgentRadiusFragment& AgentRadius = Context.GetExternalData(AgentRadiusHandle);
	const FAgentHeightFragment& AgentHeight = Context.GetExternalData(AgentHeightHandle);
	const FVector AgentLocation = Context.GetExternalData(TransformHandle).GetTransform().GetLocation();
	const FNavAgentProperties NavAgentProperties(AgentRadius.Radius, AgentHeight.Height);

	UNavigationSystemV1* NavMeshSubsystem = Cast<UNavigationSystemV1>(Context.GetWorld()->GetNavigationSystem());
	if (!NavMeshSubsystem)
	{
		MASSBEHAVIOR_LOGF(Warning, "Missing navigation system.");
		return ERequestPathResult::Failed;
	}

	const ANavigationData* NavData = NavMeshSubsystem->GetNavDataForProps(NavAgentProperties, AgentLocation);

	if (!NavData || !InTargetLocation.EndOfPathPosition.IsSet())
	{
		MASSBEHAVIOR_LOGF(Warning, "%ls", !NavData ? TEXT("Invalid NavData") : TEXT("EndOfPathPosition not set") );
		return ERequestPathResult::Failed;
	}

	const FVector AgentNavLocation = UE::MassNavigation::GetAgentFeetLocation(Context.GetExternalDataPtr(HeightAboveFeetHandle),
		AgentLocation);
	const FVector EndLocation = InTargetLocation.EndOfPathPosition.GetValue();

	// Building a filter can write the nav data's filter cache and run Blueprint, and its query-time code can be game code, so a query with a
	// filter class is made on the game thread, where AI controllers make theirs, and so is the path's corridor, whose walls the filter is
	// asked about too. Links are asked about the agent wherever the query runs, as they were asked about the navigation system before.
	// BH-RULE: Custom links' IsLinkPathfindingAllowed has run where the task's FindPath runs since before the actor became the querier, when
	// the querier was the navigation system, which links like UFortDoorLinkComponent also run their checks for.
	if (!IsInGameThread() && InstanceData.FilterClass)
	{
		const TSharedRef<FMassNavMeshPendingPathQuery> PendingPathQuery = MakeShared<FMassNavMeshPendingPathQuery>();
		PendingPathQuery->NavData = NavData;
		PendingPathQuery->TargetLocation = InTargetLocation;
		InstanceData.PendingPathQuery = PendingPathQuery;

		// Stand rather than keep following whatever move came before while the query is made.
		FMassMoveTargetFragment& MoveTarget = Context.GetExternalData(MoveTargetHandle);
		MoveTarget.CreateNewAction(EMassMovementAction::Stand, *Context.GetWorld());
		MoveTarget.Center = AgentNavLocation;
		UE::MassNavigation::ActivateActionStand(Context.GetOwner(), MassContext.GetEntity(), /*DesiredSpeed*/0.f, MoveTarget,
			Context.GetExternalData(ShortPathHandle));

		const FMassEntityHandle Entity = MassContext.GetEntity();
		const TWeakObjectPtr<UWorld> WeakWorld = Context.GetWorld();
		const TWeakObjectPtr<UNavigationSystemV1> WeakNavigationSystem = NavMeshSubsystem;
		const TSubclassOf<UNavigationQueryFilter> FilterClass = InstanceData.FilterClass;
		const FNavCorridorParams CorridorParams = UE::MassBehavior::Private::MakeCorridorParams(InstanceData);
		const float OffsetCornersFromBoundaries = InstanceData.OffsetCornersFromBoundaries;
		const float EndDistanceThreshold = InstanceData.EndDistanceThreshold;
		MassContext.GetMassEntityExecutionContext().Defer().PushCommand<FMassDeferredSetCommand>(
			[PendingPathQuery, Entity, WeakWorld, WeakNavigationSystem, FilterClass, NavAgentProperties, AgentNavLocation, EndLocation,
				CorridorParams, OffsetCornersFromBoundaries, EndDistanceThreshold]
			(FMassEntityManager& EntityManager)
			{
				const UNavigationSystemV1* NavigationSystem = WeakNavigationSystem.Get();
				const ANavigationData* NavData = PendingPathQuery->NavData.Get();
				if (NavigationSystem && NavData)
				{
					const FMassActorFragment* ActorFragment = EntityManager.IsEntityActive(Entity)
						? EntityManager.GetFragmentDataPtr<FMassActorFragment>(Entity) : nullptr;
					const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavigationSystem, *NavData,
						ActorFragment ? ActorFragment->Get() : nullptr, FilterClass, AgentNavLocation, EndLocation);
					FPathFindingResult& Result = PendingPathQuery->Result;
					Result = NavData->FindPath(NavAgentProperties, Query);
					PendingPathQuery->QueryFilter = Query.QueryFilter;

					// The agent stands where the query started until the task follows the path.
					if (Result.IsSuccessful())
					{
						const FSharedConstNavQueryFilter NavQueryFilter = Query.QueryFilter ? Query.QueryFilter : NavData->GetDefaultQueryFilter();
						UE::MassBehavior::Private::PrepareFoundPath(*Result.Path, *NavData, NavQueryFilter, AgentNavLocation,
							NavAgentProperties.AgentHeight, EndDistanceThreshold);
						if (Result.Path->GetPathPoints().Num() > 1)
						{
							FMassNavMeshCachedPathFragment BuiltPath;
							BuiltPath.NavPath = Result.Path;
							UE::MassBehavior::Private::BuildPathSections(BuiltPath, *NavData, NavQueryFilter, CorridorParams,
								OffsetCornersFromBoundaries);
							PendingPathQuery->Sections = MoveTemp(BuiltPath.Sections);
							PendingPathQuery->Corridor = MoveTemp(BuiltPath.Corridor);
						}
					}
				}
				PendingPathQuery->bDone = true;

				// The task is only ticked when signaled.
				if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(WeakWorld.Get()))
				{
					SignalSubsystem->SignalEntity(UE::Mass::Signals::FollowPointPathDone, Entity);
				}
			});
		MASSBEHAVIOR_LOGF(Verbose, "queued the path query with filter %ls on the game thread", *GetNameSafe(FilterClass.Get()));
		return ERequestPathResult::WaitingForGameThread;
	}

	const FMassActorFragment* ActorFragment = Context.GetExternalDataPtr(ActorHandle);
	const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavMeshSubsystem, *NavData,
		ActorFragment ? ActorFragment->Get() : nullptr, InstanceData.FilterClass, AgentNavLocation, EndLocation);
	if (bDisplayDebug)
	{
		MASSBEHAVIOR_LOGF(Verbose, "requesting synchronous path");
	}
	FPathFindingResult Result = NavData->FindPath(NavAgentProperties, Query);

	return FollowPath(Context, InTargetLocation, *NavData, Result, Query.QueryFilter, AgentNavLocation, /*PendingPathQuery*/nullptr)
		? ERequestPathResult::Requested : ERequestPathResult::Failed;
}

FMassNavMeshPathFollowTask::ERequestPathResult FMassNavMeshPathFollowTask::FollowPendingPath(FStateTreeExecutionContext& Context) const
{
	FMassNavMeshPathFollowTaskInstanceData& InstanceData = Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this);
	if (!InstanceData.PendingPathQuery->bDone)
	{
		return ERequestPathResult::WaitingForGameThread;
	}

	const TSharedPtr<FMassNavMeshPendingPathQuery> PendingPathQuery = MoveTemp(InstanceData.PendingPathQuery);
	InstanceData.PendingPathQuery.Reset();
	const ANavigationData* NavData = PendingPathQuery->NavData.Get();
	if (!NavData)
	{
		MASSBEHAVIOR_LOGF(Warning, "Invalid NavData");
		return ERequestPathResult::Failed;
	}

	MASSBEHAVIOR_LOGF(Verbose, "following the path queried on the game thread");

	const FVector AgentNavLocation = UE::MassNavigation::GetAgentFeetLocation(Context.GetExternalDataPtr(HeightAboveFeetHandle),
		Context.GetExternalData(TransformHandle).GetTransform().GetLocation());
	return FollowPath(Context, PendingPathQuery->TargetLocation, *NavData, PendingPathQuery->Result, PendingPathQuery->QueryFilter,
		AgentNavLocation, PendingPathQuery.Get()) ? ERequestPathResult::Requested : ERequestPathResult::Failed;
}

bool FMassNavMeshPathFollowTask::FollowPath(FStateTreeExecutionContext& Context, const FMassTargetLocation& InTargetLocation,
	const ANavigationData& NavData, FPathFindingResult& Result, const FSharedConstNavQueryFilter& QueryFilter, const FVector& AgentNavLocation,
	FMassNavMeshPendingPathQuery* PendingPathQuery) const
{
	FMassStateTreeExecutionContext& MassContext = static_cast<FMassStateTreeExecutionContext&>(Context);
	FMassNavMeshPathFollowTaskInstanceData& InstanceData = Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this);

	bool bDisplayDebug = false;
#if WITH_MASSGAMEPLAY_DEBUG
	bDisplayDebug = UE::Mass::Debug::IsDebuggingEntity(MassContext.GetEntity());
#endif // WITH_MASSGAMEPLAY_DEBUG

	if (Result.IsSuccessful())
	{
		// A path queried on the game thread was readied there, from where the query started.
		const FSharedConstNavQueryFilter NavQueryFilter = QueryFilter ? QueryFilter : NavData.GetDefaultQueryFilter();
		if (!PendingPathQuery)
		{
			if (const int32 NumRemovedPoints = UE::MassBehavior::Private::PrepareFoundPath(*Result.Path, NavData, NavQueryFilter, AgentNavLocation,
				Context.GetExternalData(AgentHeightHandle).Height, InstanceData.EndDistanceThreshold))
			{
				MASSBEHAVIOR_LOGF(Verbose, "removed %d detour point(s) after nav links", NumRemovedPoints);
			}
		}

		if (Result.Path.Get()->GetPathPoints().Num() > 1)
		{
			// A path was found
			if (bDisplayDebug)
			{
				MASSBEHAVIOR_LOGF(Verbose, "path found");
			}

			FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);
			CachedPathFragment.NavPath = Result.Path;

			CachedPathFragment.PathSource = EMassNavigationPathSource::NavMesh;

			const FNavCorridorParams CorridorParams = UE::MassBehavior::Private::MakeCorridorParams(InstanceData);

			MASSBEHAVIOR_LOGF(Verbose, "FMassNavMeshPathFollowTask::RequestPath");
			MASSBEHAVIOR_LOGF(Verbose, "Start: %ls, End: %ls",
				*CachedPathFragment.NavPath->GetPathPoints()[0].Location.ToCompactString(),
				*CachedPathFragment.NavPath->GetPathPoints().Last().Location.ToCompactString());
			MASSBEHAVIOR_LOGF(Verbose, "Corridor params - %ls", *CorridorParams.ToString());

			if (PendingPathQuery && PendingPathQuery->Corridor.IsValid())
			{
				CachedPathFragment.Sections = MoveTemp(PendingPathQuery->Sections);
				CachedPathFragment.Corridor = MoveTemp(PendingPathQuery->Corridor);
				CachedPathFragment.CustomNavLinkReachCheck.Reset();
			}
			else
			{
				UE::MassBehavior::Private::BuildPathSections(CachedPathFragment, NavData, NavQueryFilter, CorridorParams,
					InstanceData.OffsetCornersFromBoundaries);
			}
			MASSBEHAVIOR_LOGF(Verbose, "Path split in %d section(s)", CachedPathFragment.Sections.Num());
			if (bDisplayDebug)
			{
				for (const FMassNavMeshPathSection& Section : CachedPathFragment.Sections)
				{
					if (Section.bIsNavLink)
					{
						MASSBEHAVIOR_LOGF(Verbose, "Nav link section at path points %d-%d, area %ls (ID %d, flags 0x%x)",
							Section.StartPathPointIndex, Section.EndPathPointIndex, *GetNameSafe(Section.LinkAreaClass.Get()),
							Section.LinkAreaID, Section.LinkAreaFlags);
					}
				}
			}

			FMassMoveTargetFragment& MoveTarget = Context.GetExternalData(MoveTargetHandle);
			CachedPathFragment.EndOfPathIntent = InTargetLocation.EndOfPathIntent;

			// Update MoveTarget
			const FMassMovementParameters& MovementParams = Context.GetExternalData(MovementParamsHandle);
			float DesiredSpeed = FMath::Min(
				MovementParams.GenerateDesiredSpeed(InstanceData.MovementStyle, MassContext.GetEntity().Index) * InstanceData.SpeedScale,
				MovementParams.MaxSpeed);

			// Apply DesiredMaxSpeedOverride
			const FMassDesiredMovementFragment& DesiredMovementFragment = Context.GetExternalData(DesiredMovementHandle);
			DesiredSpeed = FMath::Min(DesiredSpeed, DesiredMovementFragment.DesiredMaxSpeedOverride);

			MoveTarget.DesiredSpeed.Set(DesiredSpeed);

			CachedPathFragment.CurrentSectionIndex = INDEX_NONE;
			// BH-RULE: Starting a custom link at the path start without HasReachedLinkStart matches UPathFollowingComponent::SetMoveSegment.
			ReachPortal(Context, /*PortalIndex*/0);
			RequestShortPathFromPortal(Context, /*StartPortalIndex*/0, /*NumLeadingPoints*/0);

			MoveTarget.CreateNewAction(EMassMovementAction::Move, *Context.GetWorld());

			return true;
		}

		// A single point path means the agent already stands at the closest reachable location, so there is nothing to follow.
		FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);
		CachedPathFragment.NavPath = Result.Path;
		CachedPathFragment.Sections.Reset();
		CachedPathFragment.Corridor.Reset();
		CachedPathFragment.CurrentSectionIndex = INDEX_NONE;

		// Stop where the agent is, rather than keep steering toward the target of whatever move came before. The point is within 1 unit of
		// the agent in 2D but can be above or below it, and height smoothing follows the move target while standing too, so stand on the
		// point to bring the agent back to the navmesh height.
		FMassMoveTargetFragment& MoveTarget = Context.GetExternalData(MoveTargetHandle);
		MoveTarget.CreateNewAction(EMassMovementAction::Stand, *Context.GetWorld());
		const TArray<FNavPathPoint>& SinglePathPoints = Result.Path->GetPathPoints();
		MoveTarget.Center = SinglePathPoints.IsEmpty() ? AgentNavLocation : SinglePathPoints[0].Location;
		UE::MassNavigation::ActivateActionStand(Context.GetOwner(), MassContext.GetEntity(), /*DesiredSpeed*/0.f,
			MoveTarget, Context.GetExternalData(ShortPathHandle));

		MASSBEHAVIOR_LOGF(Verbose, "single point path, already at the closest reachable location.");
		return true;
	}

	MASSBEHAVIOR_LOGF(Warning, "Failed to find a path, result: %ls (start: %ls, end: %ls",
		 *UEnum::GetValueAsString(Result.Result), *AgentNavLocation.ToCompactString(),
		 *InTargetLocation.EndOfPathPosition.Get(FVector::ZeroVector).ToCompactString());

	return false;
}

bool FMassNavMeshPathFollowTask::UpdateShortPath(FStateTreeExecutionContext& Context) const
{
	FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);
	MASSBEHAVIOR_LOGF(Verbose, "updating short path, starting at index %i", CachedPathFragment.NavPathNextStartIndex);

	// The previous short path was done at its update point, which is the first point after the leading points of the next one.
	const int32 StartPortalIndex = CachedPathFragment.NavPathNextStartIndex;

	// Carry the agent's own progress over to the next short path, which starts at the previous one's point at StartPortalIndex. The update
	// can be triggered by the move target alone, so the agent can still be anywhere behind the update point.
	FMassNavMeshShortPathFragment& ShortPathFragment = Context.GetExternalData(ShortPathHandle);
	const int32 PreviousPointIndexAtStart = FMath::Max(ShortPathFragment.UpdatePointIndex - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);
	const float EntityProgressDistance = FMath::Max(0.f, ShortPathFragment.EntityProgressDistance
		- ShortPathFragment.Points[PreviousPointIndexAtStart].Distance.Get());

	ReachPortal(Context, StartPortalIndex + FMassNavMeshCachedPathFragment::NumLeadingPoints);
	RequestShortPathFromPortal(Context, StartPortalIndex, FMassNavMeshCachedPathFragment::NumLeadingPoints);
	ShortPathFragment.EntityProgressDistance = EntityProgressDistance;

	return true;
}

void FMassNavMeshPathFollowTask::RequestShortPathFromPortal(FStateTreeExecutionContext& Context,
	const int32 StartPortalIndex, const uint8 NumLeadingPoints) const
{
	FMassNavMeshPathFollowTaskInstanceData& InstanceData = Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this);
	FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);

	// Make the start of the next nav link the update point, so that the agent itself reaches it before using the link, like UPathFollowingComponent
	// does with its nav link acceptance radius. Custom links are also notified at that moment.
	int32 UpdatePortalIndex = INDEX_NONE;
	for (const FMassNavMeshPathSection& Section : CachedPathFragment.Sections)
	{
		if (Section.bIsNavLink && Section.StartPortalIndex > StartPortalIndex + NumLeadingPoints)
		{
			UpdatePortalIndex = Section.StartPortalIndex;
			break;
		}
	}

	// While on a nav link, make its end the update point instead, so that the task is ticked once the agent itself is across. Updates
	// can otherwise be triggered by the move target alone, which can get ahead of the agent, so the short path could go on past the link
	// before the agent is across, while the end of the path only counts once it is, see UE::MassNavigation::HasReachedEndOfPath. A custom
	// link is also finished then, by ReachPortal. Actors finish when the link resumes their path following, but agents walk the link
	// themselves.
	// The acceptance radius lets the agent take a link before quite reaching its start, but the link end only counts once the agent is past it,
	// and at its height, as the ends of a vertical link share a 2D position.
	bool bUpdateAtLinkEnd = false;
	if (CachedPathFragment.Sections.IsValidIndex(CachedPathFragment.CurrentSectionIndex))
	{
		const FMassNavMeshPathSection& CurrentSection = CachedPathFragment.Sections[CachedPathFragment.CurrentSectionIndex];
		if (CurrentSection.bIsNavLink && CurrentSection.EndPortalIndex > StartPortalIndex + NumLeadingPoints)
		{
			UpdatePortalIndex = CurrentSection.EndPortalIndex;
			bUpdateAtLinkEnd = true;
		}
	}

	const float NavLinkAcceptanceRadius = InstanceData.bOverrideNavLinkAcceptanceRadius
		? InstanceData.NavLinkAcceptanceRadius
		: GetDefault<UMassBehaviorSettings>()->NavLinkAcceptanceRadius;

	// The acceptance radius is 2D, so a link start or end also needs the agent within about half its height of it, as UPathFollowingComponent
	// checks, so that an agent on another floor right above or below it doesn't count as there. No tighter than that, as the agent's height
	// can differ from the point's: an agent whose actor drives its transform stands on the ground, e.g. on a slope or a step next to a link end,
	// and height smoothing stops short of the move target's, see FMassNavMeshShortPathFragment::UpdatePointReachHeight. At the end of a
	// vertical link, where only the height tells the ends apart, UE::MassNavigation::GetUpdatePointReach lowers it.
	constexpr float BlockDistance = FMassNavMeshShortPathFragment::UpdatePointBlockDistance;
	const float LinkReachHeight = FMath::Max(0.5f * Context.GetExternalData(AgentHeightHandle).Height, BlockDistance);
	// That includes a link end that ends the path, as UPathFollowingComponent also accepts its destination within about the agent's half
	// height. The end of path distance only applies there, when it is larger.
	const bool bLinkEndEndsPath = CachedPathFragment.Corridor.IsValid() && UpdatePortalIndex == CachedPathFragment.Corridor->Portals.Num() - 1;
	const float LinkEndReachHeight = bLinkEndEndsPath ? FMath::Max(InstanceData.EndDistanceThreshold, LinkReachHeight) : LinkReachHeight;

	FMassNavMeshShortPathFragment& ShortPathFragment = Context.GetExternalData(ShortPathHandle);
	ShortPathFragment.RequestShortPath(CachedPathFragment.Corridor, StartPortalIndex, NumLeadingPoints,
		InstanceData.EndDistanceThreshold, UpdatePortalIndex,
		bUpdateAtLinkEnd ? 0.f : NavLinkAcceptanceRadius, bUpdateAtLinkEnd ? LinkEndReachHeight : LinkReachHeight,
		CachedPathFragment.Sections);
	ShortPathFragment.UpdatePointBlockTimeout = InstanceData.NavLinkBlockTimeout;

	CachedPathFragment.NavPathNextStartIndex = (uint16)(StartPortalIndex
		+ FMath::Max(ShortPathFragment.UpdatePointIndex - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0));

	// A custom link's own reach condition replaces the usual one, so it is asked while the agent is still on its way, not only once the
	// short path gets to the link start. Like the notifications, only with bNotifyCustomNavLinks, as links that expect a
	// UPathFollowingComponent would judge an actor wrongly.
	CachedPathFragment.CustomNavLinkReachCheck.Reset();
	const int32 UpdatePointPortalIndex = StartPortalIndex + ShortPathFragment.UpdatePointIndex;
	const FMassNavMeshPathSection* CustomNavLinkSection = InstanceData.bNotifyCustomNavLinks && !bUpdateAtLinkEnd
		&& ShortPathFragment.bAgentMustReachUpdatePoint
		? UE::MassBehavior::Private::FindCustomNavLinkStartingAt(CachedPathFragment, UpdatePointPortalIndex) : nullptr;
	if (CustomNavLinkSection != nullptr)
	{
		const TSharedRef<FMassNavMeshCustomNavLinkReachCheck> ReachCheck = MakeShared<FMassNavMeshCustomNavLinkReachCheck>();
		ReachCheck->LinkStartPortalIndex = UpdatePointPortalIndex;
		ReachCheck->LastProgressTime = Context.GetWorld()->GetTimeSeconds();
		CachedPathFragment.CustomNavLinkReachCheck = ReachCheck;
		AskCustomNavLinkReachCondition(Context, *CustomNavLinkSection, ReachCheck);
	}

	// Steering only slows down for arrival when the intent at goal is Stand, so only the last short path of the path keeps the original intent.
	FMassMoveTargetFragment& MoveTarget = Context.GetExternalData(MoveTargetHandle);
	MoveTarget.IntentAtGoal = ShortPathFragment.bPartialResult ? EMassMovementAction::Move : CachedPathFragment.EndOfPathIntent;
}

void FMassNavMeshPathFollowTask::ReachPortal(FStateTreeExecutionContext& Context, const int32 PortalIndex) const
{
	const FMassNavMeshPathFollowTaskInstanceData& InstanceData = Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this);
	FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);

	// Once past the end of the current link, the custom move on it is over.
	if (CachedPathFragment.Sections.IsValidIndex(CachedPathFragment.CurrentSectionIndex)
		&& CachedPathFragment.Sections[CachedPathFragment.CurrentSectionIndex].bIsNavLink
		&& CachedPathFragment.Sections[CachedPathFragment.CurrentSectionIndex].EndPortalIndex <= PortalIndex)
	{
		FinishUsingCustomNavLink(Context);
	}

	// A short path can cover several sections, so enter every section starting at or before the reached portal.
	while (CachedPathFragment.Sections.IsValidIndex(CachedPathFragment.CurrentSectionIndex + 1)
		&& CachedPathFragment.Sections[CachedPathFragment.CurrentSectionIndex + 1].StartPortalIndex <= PortalIndex)
	{
		CachedPathFragment.CurrentSectionIndex++;
		const FMassNavMeshPathSection& Section = CachedPathFragment.Sections[CachedPathFragment.CurrentSectionIndex];
		MASSBEHAVIOR_LOGF(Verbose, "reached section %d (%ls), path points %d-%d", CachedPathFragment.CurrentSectionIndex,
			Section.bIsNavLink ? TEXT("nav link") : TEXT("walk"), Section.StartPathPointIndex, Section.EndPathPointIndex);

		// Like actors, agents keep walking across nav links; custom links are only notified.
		if (Section.bIsNavLink && Section.CustomNavLinkId != FNavLinkId::Invalid && InstanceData.bNotifyCustomNavLinks)
		{
			StartUsingCustomNavLink(Context, Section);
		}
	}
}

void FMassNavMeshPathFollowTask::StartUsingCustomNavLink(FStateTreeExecutionContext& Context, const FMassNavMeshPathSection& Section) const
{
	FinishUsingCustomNavLink(Context);

	const FMassStateTreeExecutionContext& MassContext = static_cast<FMassStateTreeExecutionContext&>(Context);
	const FMassEntityHandle Entity = MassContext.GetEntity();
	const FNavLinkId CustomNavLinkId = Section.CustomNavLinkId;
	const FNavPathPoint LinkStart = Section.LinkStart;
	const FNavPathPoint LinkEnd = Section.LinkEnd;
	const FVector DestPoint = LinkEnd.Location;
	const TWeakObjectPtr<UWorld> WeakWorld = Context.GetWorld();
	const TSharedRef<FMassNavMeshCustomNavLinkUse> CustomNavLinkUse = MakeShared<FMassNavMeshCustomNavLinkUse>();

	// The link's own reach condition, if it was asked, was asked with the entity's actor then, or skipped for want of one, but Mass can
	// change the entity's actor before this runs.
	const TSharedPtr<FMassNavMeshCustomNavLinkReachCheck>& ReachCheck = Context.GetExternalData(CachedPathHandle).CustomNavLinkReachCheck;
	const bool bReachChecked = ReachCheck.IsValid() && ReachCheck->LinkStartPortalIndex == Section.StartPortalIndex;
	const TWeakObjectPtr<const UObject> ReachCheckedAgent = bReachChecked ? ReachCheck->Agent : TWeakObjectPtr<const UObject>();

	// StateTree tasks can run on worker threads, but custom links are game objects that can run game code, so they are notified
	// on the game thread when the commands are flushed. The link and the entity's actor are also looked up there, as both belong to
	// the game thread.
	MassContext.GetMassEntityExecutionContext().Defer().PushCommand<FMassDeferredSetCommand>(
		[Entity, CustomNavLinkId, LinkStart, LinkEnd, DestPoint, bReachChecked, ReachCheckedAgent, WeakWorld, CustomNavLinkUse]
		(FMassEntityManager& EntityManager)
		{
			const UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(WeakWorld.Get());
			INavLinkCustomInterface* CustomNavLink = NavSys ? NavSys->GetCustomLink(CustomNavLinkId) : nullptr;
			UObject* CustomNavLinkObject = Cast<UObject>(CustomNavLink);
			FMassActorFragment* ActorFragment = EntityManager.IsEntityActive(Entity)
				? EntityManager.GetFragmentDataPtr<FMassActorFragment>(Entity) : nullptr;

			// The agent identifies the mover to the link. Without an actor there is nothing to pass, so the link is not notified.
			AActor* Agent = ActorFragment ? ActorFragment->GetMutable() : nullptr;
			if (CustomNavLink == nullptr || CustomNavLinkObject == nullptr || Agent == nullptr)
			{
				UE_CLOGF(CustomNavLinkObject != nullptr && Agent == nullptr, LogMassBehavior, Verbose,
					"Entity [%ls] has no actor, custom nav link %ls not notified",
					*Entity.DebugGetDescription(), *GetNameSafe(CustomNavLinkObject));
				return;
			}

			// The reach condition is the link's for the actor that uses it, so ask it again for another one than it was asked for, e.g. one
			// the entity only got since. Where the link doesn't take that actor as at its start, the entity walks the link like one without
			// an actor, as it has already started on it.
			if (bReachChecked && ReachCheckedAgent.Get() != Agent)
			{
				bool bRefused = false;
				if (const FTransformFragment* TransformFragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(Entity))
				{
					const FMassNavMeshCustomNavLinkReachCheck::EResult Result = UE::MassNavigation::AskCustomNavLinkReach(CustomNavLink, Agent,
						TransformFragment->GetTransform().GetLocation(),
						EntityManager.GetFragmentDataPtr<FMassTransformHeightAboveFeetFragment>(Entity), LinkStart, LinkEnd);
					bRefused = Result == FMassNavMeshCustomNavLinkReachCheck::EResult::NotReached;
				}
				else
				{
					bRefused = CustomNavLink->IsLinkUsingCustomReachCondition(Agent);
				}

				if (bRefused)
				{
					UE_LOGF(LogMassBehavior, Verbose,
						"Entity [%ls] has another actor than custom nav link %ls was asked for, which it doesn't take as at its start, not notified",
						*Entity.DebugGetDescription(), *GetNameSafe(CustomNavLinkObject));
					return;
				}
			}

			// Only a link that takes a custom move is finished later, so a UNavLinkCustomComponent without a move delegate keeps the agent in
			// its MovingAgents, as it does for actors, which is that component's behavior to change rather than this task's.
			FMassNavMeshCustomNavLinkUse StartedUse;
			const bool bCustomMove = UE::MassNavigation::StartUsingCustomNavLink(CustomNavLink, Agent, DestPoint, StartedUse);
			UE_LOGF(LogMassBehavior, Verbose, "Entity [%ls] %ls custom nav link %ls", *Entity.DebugGetDescription(),
				bCustomMove ? TEXT("custom move using") : TEXT("notified"), *GetNameSafe(CustomNavLinkObject));

			// The link runs game code, which can destroy the entity, and without it the task won't finish the custom move later. That code
			// can destroy the actor too, which the link still holds, e.g. in UNavLinkCustomComponent::MovingAgents, so it is told even then.
			// BH-RULE: A custom move whose actor is destroyed while its entity lives on is never finished, which matches
			// UPathFollowingComponent, as it sends no OnLinkMoveFinished when it is destroyed, so UNavLinkCustomComponent::MovingAgents keeps
			// such a dead entry for actors too.
			if (EntityManager.IsEntityActive(Entity))
			{
				*CustomNavLinkUse = StartedUse;
			}
			else if (bCustomMove)
			{
				UE::MassNavigation::FinishUsingCustomNavLink(StartedUse, UE::MassNavigation::EGoneCustomNavLinkUse::FinishUntilCollected);
			}
		});

	Context.GetExternalData(CachedPathHandle).CustomNavLinkUse = CustomNavLinkUse;
}

void FMassNavMeshPathFollowTask::FinishUsingCustomNavLink(FStateTreeExecutionContext& Context) const
{
	// Whether the link accepted a custom move is only known on the game thread, so finish every start, but skip the command otherwise.
	FMassNavMeshCachedPathFragment& TaskCachedPathFragment = Context.GetExternalData(CachedPathHandle);
	if (!TaskCachedPathFragment.CustomNavLinkUse.IsValid())
	{
		return;
	}
	const TSharedRef<FMassNavMeshCustomNavLinkUse> CustomNavLinkUse = TaskCachedPathFragment.CustomNavLinkUse.ToSharedRef();
	TaskCachedPathFragment.CustomNavLinkUse.Reset();

	const FMassStateTreeExecutionContext& MassContext = static_cast<FMassStateTreeExecutionContext&>(Context);
	const FMassEntityHandle Entity = MassContext.GetEntity();
	const TWeakObjectPtr<UWorld> WeakWorld = Context.GetWorld();

	// Deferred like StartUsingCustomNavLink, and queued after the start it finishes, so it runs once that start has recorded the link.
	MassContext.GetMassEntityExecutionContext().Defer().PushCommand<FMassDeferredSetCommand>(
		[Entity, CustomNavLinkUse, WeakWorld](FMassEntityManager& EntityManager)
		{
			UObject* CustomNavLinkObject = CustomNavLinkUse->CustomNavLink.Get();
			const AActor* AgentActor = Cast<AActor>(CustomNavLinkUse->Agent.Get());

			// Mass representation pools actors, so by now the actor can be another entity's. Links know movers only by object, so if that
			// entity is using this link too, finishing here would take it off the link, and its own finish will do that instead.
			UMassActorSubsystem* ActorSubsystem = UWorld::GetSubsystem<UMassActorSubsystem>(WeakWorld.Get());
			if (ActorSubsystem != nullptr && CustomNavLinkObject != nullptr && AgentActor != nullptr)
			{
				const FMassEntityHandle AgentEntity = ActorSubsystem->GetEntityHandleFromActor(AgentActor);
				const FMassNavMeshCachedPathFragment* AgentCachedPathFragment = AgentEntity.IsSet() && AgentEntity != Entity
					&& EntityManager.IsEntityActive(AgentEntity)
					? EntityManager.GetFragmentDataPtr<FMassNavMeshCachedPathFragment>(AgentEntity) : nullptr;
				if (AgentCachedPathFragment != nullptr && AgentCachedPathFragment->CustomNavLinkUse.IsValid()
					&& AgentCachedPathFragment->CustomNavLinkUse->CustomNavLink.Get() == CustomNavLinkObject
					&& AgentCachedPathFragment->CustomNavLinkUse->Agent.Get() == AgentActor)
				{
					*CustomNavLinkUse = FMassNavMeshCustomNavLinkUse();
					return;
				}
			}

			// Logged before the link is told, as the link runs game code that can log too.
			UE_CLOGF(CustomNavLinkObject != nullptr && CustomNavLinkUse->Agent.IsValid(), LogMassBehavior, Verbose,
				"Entity [%ls] finished custom move using nav link %ls", *Entity.DebugGetDescription(), *GetNameSafe(CustomNavLinkObject));
			UE::MassNavigation::FinishUsingCustomNavLink(*CustomNavLinkUse, UE::MassNavigation::EGoneCustomNavLinkUse::Skip);
		});
}

bool FMassNavMeshPathFollowTask::HasReachedCustomNavLinkStart(FStateTreeExecutionContext& Context, bool& bOutBlocked) const
{
	bOutBlocked = false;
	const FMassNavMeshPathFollowTaskInstanceData& InstanceData = Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this);
	FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);

	const int32 ReachedPortalIndex = CachedPathFragment.NavPathNextStartIndex + FMassNavMeshCachedPathFragment::NumLeadingPoints;
	const FMassNavMeshPathSection* LinkSection = InstanceData.bNotifyCustomNavLinks
		? UE::MassBehavior::Private::FindCustomNavLinkStartingAt(CachedPathFragment, ReachedPortalIndex) : nullptr;
	TSharedPtr<FMassNavMeshCustomNavLinkReachCheck>& ReachCheck = CachedPathFragment.CustomNavLinkReachCheck;
	if (LinkSection == nullptr)
	{
		ReachCheck.Reset();
		return true;
	}

	if (!ReachCheck.IsValid() || ReachCheck->LinkStartPortalIndex != ReachedPortalIndex)
	{
		// Where a custom link starts at the end of another, the agent is off the first one, so it is finished before the next is asked,
		// whose condition can depend on it.
		if (CachedPathFragment.Sections.IsValidIndex(CachedPathFragment.CurrentSectionIndex)
			&& CachedPathFragment.Sections[CachedPathFragment.CurrentSectionIndex].bIsNavLink
			&& CachedPathFragment.Sections[CachedPathFragment.CurrentSectionIndex].EndPortalIndex <= ReachedPortalIndex)
		{
			FinishUsingCustomNavLink(Context);
		}
		ReachCheck = MakeShared<FMassNavMeshCustomNavLinkReachCheck>();
		ReachCheck->LinkStartPortalIndex = ReachedPortalIndex;
		ReachCheck->LastProgressTime = Context.GetWorld()->GetTimeSeconds();
		ReachCheck->bAskedFromSegmentIntoLink = true;
		AskCustomNavLinkReachCondition(Context, *LinkSection, ReachCheck.ToSharedRef());
		return false;
	}

	switch (ReachCheck->Result)
	{
	// A check that lets the agent in is kept for StartUsingCustomNavLink, which asks again should the entity's actor have changed.
	case FMassNavMeshCustomNavLinkReachCheck::EResult::NoCustomCondition:
		return true;
	case FMassNavMeshCustomNavLinkReachCheck::EResult::Reached:
		if (ReachCheck->bAskedFromSegmentIntoLink)
		{
			return true;
		}
		ReachCheck->Result = FMassNavMeshCustomNavLinkReachCheck::EResult::Pending;
		ReachCheck->bAskedFromSegmentIntoLink = true;
		AskCustomNavLinkReachCondition(Context, *LinkSection, ReachCheck.ToSharedRef());
		return false;
	case FMassNavMeshCustomNavLinkReachCheck::EResult::Pending:
		return false;
	case FMassNavMeshCustomNavLinkReachCheck::EResult::NotReached:
		break;
	}

	// Like the block detection of the short path, only time without getting closer to the link start counts.
	const double CurrentTime = Context.GetWorld()->GetTimeSeconds();
	const FVector::FReal DistanceToLinkStart = FVector::Dist(UE::MassNavigation::GetAgentFeetLocation(
		Context.GetExternalDataPtr(HeightAboveFeetHandle), Context.GetExternalData(TransformHandle).GetTransform().GetLocation()),
		LinkSection->LinkStart.Location);
	if (DistanceToLinkStart < ReachCheck->ClosestDistance - FMassNavMeshShortPathFragment::UpdatePointBlockDistance)
	{
		ReachCheck->ClosestDistance = DistanceToLinkStart;
		ReachCheck->LastProgressTime = CurrentTime;
	}
	else if (InstanceData.NavLinkBlockTimeout > 0.f && CurrentTime - ReachCheck->LastProgressTime >= InstanceData.NavLinkBlockTimeout)
	{
		// The agent stands at the link start while it waits, so a link that keeps refusing it there can't be used by Mass agents at all.
		MASSBEHAVIOR_LOGF(Warning,
			"custom nav link %ls kept refusing the agent at its start for %.1f s. Its reach condition (HasReachedLinkStart) must accept an "
			"agent standing at the link start, as UPathFollowingComponent stops there to ask too; turn off bNotifyCustomNavLinks for links "
			"that don't.",
			*ReachCheck->CustomNavLinkName.ToString(), InstanceData.NavLinkBlockTimeout);
		ReachCheck.Reset();
		bOutBlocked = true;
		return false;
	}

	ReachCheck->Result = FMassNavMeshCustomNavLinkReachCheck::EResult::Pending;
	ReachCheck->bAskedFromSegmentIntoLink = true;
	AskCustomNavLinkReachCondition(Context, *LinkSection, ReachCheck.ToSharedRef());
	return false;
}

void FMassNavMeshPathFollowTask::AskCustomNavLinkReachCondition(FStateTreeExecutionContext& Context, const FMassNavMeshPathSection& LinkSection,
	const TSharedRef<FMassNavMeshCustomNavLinkReachCheck>& ReachCheck) const
{
	const FMassStateTreeExecutionContext& MassContext = static_cast<FMassStateTreeExecutionContext&>(Context);
	const FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);
	const FMassEntityHandle Entity = MassContext.GetEntity();
	const FNavLinkId CustomNavLinkId = LinkSection.CustomNavLinkId;
	const FNavPathPoint LinkStart = LinkSection.LinkStart;
	const FNavPathPoint LinkEnd = LinkSection.LinkEnd;
	const TWeakObjectPtr<UWorld> WeakWorld = Context.GetWorld();

	// Asked on the game thread like the other custom link calls, with the entity's actor as the querier, as for OnLinkMoveStarted. Without
	// an actor to ask with, the usual reach check applies.
	MassContext.GetMassEntityExecutionContext().Defer().PushCommand<FMassDeferredSetCommand>(
		[Entity, CustomNavLinkId, LinkStart, LinkEnd, WeakWorld, ReachCheck](FMassEntityManager& EntityManager)
		{
			const UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(WeakWorld.Get());
			const INavLinkCustomInterface* CustomNavLink = NavSys ? NavSys->GetCustomLink(CustomNavLinkId) : nullptr;
			const bool bIsEntityActive = EntityManager.IsEntityActive(Entity);
			const FMassActorFragment* ActorFragment = bIsEntityActive ? EntityManager.GetFragmentDataPtr<FMassActorFragment>(Entity) : nullptr;
			const FTransformFragment* TransformFragment = bIsEntityActive ? EntityManager.GetFragmentDataPtr<FTransformFragment>(Entity) : nullptr;
			const AActor* Agent = ActorFragment ? ActorFragment->Get() : nullptr;

			ReachCheck->CustomNavLinkName = CustomNavLink ? GetFNameSafe(Cast<const UObject>(CustomNavLink)) : NAME_None;
			if (CustomNavLink != nullptr && Agent != nullptr && TransformFragment != nullptr)
			{
				ReachCheck->Agent = Agent;
				ReachCheck->Result = UE::MassNavigation::AskCustomNavLinkReach(CustomNavLink, Agent, TransformFragment->GetTransform().GetLocation(),
					EntityManager.GetFragmentDataPtr<FMassTransformHeightAboveFeetFragment>(Entity), LinkStart, LinkEnd);
			}
			else
			{
				// No actor the link answered for, so a start with an actor asks it then.
				ReachCheck->Agent = nullptr;
				ReachCheck->Result = FMassNavMeshCustomNavLinkReachCheck::EResult::NoCustomCondition;
			}

			// The task is only ticked when signaled, like when a short path is done. A refusal, or an answer that doesn't count yet, is asked
			// again shortly, as the agent is still moving into what the link expects.
			if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(WeakWorld.Get()))
			{
				constexpr float AskAgainDelay = 0.1f;
				if (ReachCheck->Result == FMassNavMeshCustomNavLinkReachCheck::EResult::NotReached
					|| (ReachCheck->Result == FMassNavMeshCustomNavLinkReachCheck::EResult::Reached && !ReachCheck->bAskedFromSegmentIntoLink))
				{
					SignalSubsystem->DelaySignalEntity(UE::Mass::Signals::FollowPointPathDone, Entity, AskAgainDelay);
				}
				else
				{
					SignalSubsystem->SignalEntity(UE::Mass::Signals::FollowPointPathDone, Entity);
				}
			}
		});
}

EStateTreeRunStatus FMassNavMeshPathFollowTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	FMassStateTreeExecutionContext& MassContext = static_cast<FMassStateTreeExecutionContext&>(Context);
	FMassNavMeshPathFollowTaskInstanceData& InstanceData = Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this);

	bool bDisplayDebug = false;
#if WITH_MASSGAMEPLAY_DEBUG
	bDisplayDebug = UE::Mass::Debug::IsDebuggingEntity(MassContext.GetEntity());
#endif // WITH_MASSGAMEPLAY_DEBUG
	if (bDisplayDebug)
	{
		MASSBEHAVIOR_LOGF(Verbose, "enterstate.");
	}

	// Sections from a previous path would make ExitState restore an intent this entry never overrode, if it fails before building a path.
	Context.GetExternalData(CachedPathHandle).Sections.Reset();

	if (!InstanceData.TargetLocation.EndOfPathPosition.IsSet())
	{
		MASSBEHAVIOR_LOGF(Error, "Target is not defined.");
		return EStateTreeRunStatus::Failed;
	}

	return GetRequestPathStatus(Context, RequestPath(Context, InstanceData.TargetLocation));
}

EStateTreeRunStatus FMassNavMeshPathFollowTask::GetRequestPathStatus(FStateTreeExecutionContext& Context,
	const ERequestPathResult RequestResult) const
{
	switch (RequestResult)
	{
	case ERequestPathResult::Failed:
		MASSBEHAVIOR_LOGF(Warning, "Failed to request path.");
		return EStateTreeRunStatus::Failed;
	case ERequestPathResult::WaitingForGameThread:
		return EStateTreeRunStatus::Running;
	case ERequestPathResult::Requested:
		break;
	}

	// Without movement no path done signal is sent, so a task waiting on an empty path would never be woken up again.
	if (Context.GetExternalData(CachedPathHandle).Sections.IsEmpty())
	{
		return EStateTreeRunStatus::Succeeded;
	}

	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FMassNavMeshPathFollowTask::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const
{
	FMassStateTreeExecutionContext& MassContext = static_cast<FMassStateTreeExecutionContext&>(Context);

	FMassNavMeshPathFollowTaskInstanceData& InstanceData = Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this);

	FMassNavMeshShortPathFragment& ShortPathFragment = Context.GetExternalData(ShortPathHandle);
	
	bool bDisplayDebug = false;
#if WITH_MASSGAMEPLAY_DEBUG
	bDisplayDebug = UE::Mass::Debug::IsDebuggingEntity(MassContext.GetEntity());
#endif // WITH_MASSGAMEPLAY_DEBUG
	if (bDisplayDebug)
	{
		MASSBEHAVIOR_LOGF(Verbose, "tick");
	}

	// Nothing to follow until the query made on the game thread is done.
	if (InstanceData.PendingPathQuery.IsValid())
	{
		return GetRequestPathStatus(Context, FollowPendingPath(Context));
	}

	// A custom link with its own reach condition is entered once that condition agrees, as for UPathFollowingComponent, which can be
	// before the short path gets to the link start.
	FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);
	const TSharedPtr<FMassNavMeshCustomNavLinkReachCheck> ApproachReachCheck = CachedPathFragment.CustomNavLinkReachCheck;
	if (!ShortPathFragment.IsDone() && ShortPathFragment.bPartialResult && ApproachReachCheck.IsValid()
		&& ApproachReachCheck->LinkStartPortalIndex == CachedPathFragment.NavPathNextStartIndex + FMassNavMeshCachedPathFragment::NumLeadingPoints)
	{
		// Like UPathFollowingComponent, which asks the link for its current move segment only, the agent must have reached the way into the
		// link start, see GetWayInSegmentStartIndex, as points can coincide with the link start. This goes by the segment the agent has reached,
		// while GetUpdatePointReach goes by the one it is closest to, which can be an earlier one where the path doubles back.
		const bool bOnSegmentIntoLink = ShortPathFragment.EntityReachedSegmentIndex
			>= UE::MassNavigation::GetWayInSegmentStartIndex(ShortPathFragment, ShortPathFragment.UpdatePointIndex);
		if (ApproachReachCheck->Result == FMassNavMeshCustomNavLinkReachCheck::EResult::Reached && ApproachReachCheck->bAskedFromSegmentIntoLink)
		{
			ShortPathFragment.bDone = true;
		}
		else if (ApproachReachCheck->Result == FMassNavMeshCustomNavLinkReachCheck::EResult::Reached
			|| ApproachReachCheck->Result == FMassNavMeshCustomNavLinkReachCheck::EResult::NotReached)
		{
			if (const FMassNavMeshPathSection* LinkSection = UE::MassBehavior::Private::FindCustomNavLinkStartingAt(CachedPathFragment,
				ApproachReachCheck->LinkStartPortalIndex))
			{
				ApproachReachCheck->Result = FMassNavMeshCustomNavLinkReachCheck::EResult::Pending;
				ApproachReachCheck->bAskedFromSegmentIntoLink = bOnSegmentIntoLink;
				AskCustomNavLinkReachCondition(Context, *LinkSection, ApproachReachCheck.ToSharedRef());
			}
		}
	}

	bool bBlockedAtCustomNavLink = false;
	if (ShortPathFragment.IsDone() && ShortPathFragment.bPartialResult && !ShortPathFragment.bBlocked
		&& !HasReachedCustomNavLinkStart(Context, bBlockedAtCustomNavLink))
	{
		if (!bBlockedAtCustomNavLink)
		{
			// Intermediate short paths keep moving at their end, so stop at the link start instead while the link decides, rather than
			// carry on past where it would accept the agent.
			// BH-RULE: While a custom link refuses, the move target is the link start and Stand intent keeps steering the agent onto it.
			Context.GetExternalData(MoveTargetHandle).IntentAtGoal = EMassMovementAction::Stand;
			return EStateTreeRunStatus::Running;
		}
		ShortPathFragment.bBlocked = true;
	}

	// Like a blocked move of UPathFollowingComponent, stop and fail so that the behavior can choose what to do next. ExitState finishes
	// any custom link.
	if (ShortPathFragment.IsDone() && ShortPathFragment.bBlocked)
	{
		MASSBEHAVIOR_LOGF(Log, "blocked before reaching a nav link.");
		FMassMoveTargetFragment& MoveTarget = Context.GetExternalData(MoveTargetHandle);
		MoveTarget.CreateNewAction(EMassMovementAction::Stand, *Context.GetWorld());
		MoveTarget.Center = UE::MassNavigation::GetAgentFeetLocation(Context.GetExternalDataPtr(HeightAboveFeetHandle),
			Context.GetExternalData(TransformHandle).GetTransform().GetLocation());
		UE::MassNavigation::ActivateActionStand(Context.GetOwner(), MassContext.GetEntity(), /*DesiredSpeed*/0.f, MoveTarget, ShortPathFragment);
		return EStateTreeRunStatus::Failed;
	}

	// Current path follow is done, but it was partial (i.e. many points on a curve), try again until we get there.
	if (ShortPathFragment.IsDone() && ShortPathFragment.bPartialResult)
	{
		if (!InstanceData.TargetLocation.EndOfPathPosition.IsSet())
		{
			MASSBEHAVIOR_LOGF(Error, "Target is not defined.");
			return EStateTreeRunStatus::Failed;
		}

		if (!UpdateShortPath(Context))
		{
			MASSBEHAVIOR_LOGF(Error, "Failed to update short path.");
			return EStateTreeRunStatus::Failed;
		}
	}

	return ShortPathFragment.IsDone() ? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Running;
}

void FMassNavMeshPathFollowTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this).PendingPathQuery.Reset();

	// Matches UPathFollowingComponent::OnPathFinished, which finishes the custom link whether the move succeeded or was aborted.
	FinishUsingCustomNavLink(Context);

	// Intermediate short paths override the intent at goal with Move. Put the original back, so that the next path, which reads it as its
	// end of path intent, does not inherit the override when this one is left before its end.
	// A blocked move already stood the agent, which sets its own intent at goal.
	const FMassNavMeshCachedPathFragment& CachedPathFragment = Context.GetExternalData(CachedPathHandle);
	FMassMoveTargetFragment& MoveTarget = Context.GetExternalData(MoveTargetHandle);
	if (!CachedPathFragment.Sections.IsEmpty() && MoveTarget.GetCurrentAction() == EMassMovementAction::Move)
	{
		MoveTarget.IntentAtGoal = CachedPathFragment.EndOfPathIntent;
	}
}
