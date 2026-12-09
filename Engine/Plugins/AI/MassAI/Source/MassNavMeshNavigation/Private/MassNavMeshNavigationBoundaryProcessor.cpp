// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNavMeshNavigationBoundaryProcessor.h"

#include "AI/MassEngineNavigationUtils.h"
#include "MassCommonFragments.h"
#include "MassNavMeshNavigationTypes.h"
#include "MassCommonTypes.h"
#include "MassLODFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "Avoidance/MassAvoidanceFragments.h"
#include "Mass/Debugger.h"
#include "VisualLogger/VisualLogger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNavMeshNavigationBoundaryProcessor)

namespace UE::MassNavigation::Private
{
	/**
	 * Adds the parts of a side edge within FloorHalfHeight of the agent's height. Avoidance works in 2D, so a side on another floor, e.g.
	 * past a link up or down, or the part of one sloping off to it, would push the agent around on its own.
	 */
	void AddEdgeNearAgentHeight(FMassNavigationEdgesFragment& Edges, const FVector& EdgeStart, const FVector& EdgeEnd,
		const FVector::FReal AgentZ, const FVector::FReal FloorHalfHeight);

	/**
	 * Adds a side edge, leaving out the part of it within LaneRoom of the lane of a nav link on the short path in 2D, which avoidance works
	 * in, at the lane's height. A walk section's side can reach across or along the lane of a link that turns away sharply, and would then
	 * stand in the agent's way as it crosses the link. The distance to a lane is convex along the edge, so that part is a single range of it.
	 * The fragment holds a fixed number of edges, so once full, the remaining sides are left out, which the caller adds last: those behind
	 * the agent, then those furthest ahead, which the agent gets to last and a later update makes again.
	 */
	void AddEdgeOutsideNavLinkLanes(FMassNavigationEdgesFragment& Edges, const FMassNavMeshShortPathFragment& ShortPath, const int32 SectorIndex,
		const FVector& EdgeStart, const FVector& EdgeEnd, const FVector::FReal AgentZ, const FVector::FReal FloorHalfHeight,
		const FVector::FReal LaneRoom)
	{
		const FVector EdgeStart2D = EdgeStart * FVector(1., 1., 0.);
		const FVector EdgeEnd2D = EdgeEnd * FVector(1., 1., 0.);

		// Parts of the edge to leave out, as edge parameter ranges.
		TArray<TPair<FVector::FReal, FVector::FReal>, TInlineAllocator<FMassNavMeshShortPathFragment::MaxPoints>> Gaps;
		// Only the lanes next to the side's own sector, past a section boundary that both portals were kept at, if any, as a side further
		// from a link still bounds the walk there.
		// BH-RULE: Only cutting lanes within two sectors of a side is deliberate; sides further away still bound the walk next to them.
		constexpr int32 MaxSectorsToLane = 2;
		const int32 FirstLaneIndex = FMath::Max(0, SectorIndex - MaxSectorsToLane);
		const int32 EndLaneIndex = FMath::Min<int32>(ShortPath.NumPoints - 1, SectorIndex + MaxSectorsToLane + 1);
		for (int32 PointIndex = FirstLaneIndex; PointIndex < EndLaneIndex; PointIndex++)
		{
			const FVector& LaneStart = ShortPath.Points[PointIndex].Position;
			const FVector& LaneEnd = ShortPath.Points[PointIndex + 1].Position;
			// Points can coincide where a section boundary keeps both of its portals, with no lane between them.
			if (!ShortPath.Points[PointIndex].bNoBoundaryToNext || FVector::DistSquared(LaneStart, LaneEnd) <= UE_KINDA_SMALL_NUMBER)
			{
				continue;
			}
			const FVector LaneStart2D = LaneStart * FVector(1., 1., 0.);
			const FVector LaneEnd2D = LaneEnd * FVector(1., 1., 0.);
			const auto GetDistanceToLane = [&EdgeStart2D, &EdgeEnd2D, &LaneStart2D, &LaneEnd2D](const FVector::FReal T)
				{
					return FMath::PointDistToSegment(FMath::Lerp(EdgeStart2D, EdgeEnd2D, T), LaneStart2D, LaneEnd2D);
				};

			// Closest point of the edge to the lane, by ternary search, then where the distance gets back to LaneRoom on either side of it.
			constexpr int32 NumSearchSteps = 20;
			FVector::FReal Low = 0.;
			FVector::FReal High = 1.;
			for (int32 Step = 0; Step < NumSearchSteps; Step++)
			{
				const FVector::FReal Third = (High - Low) / 3.;
				if (GetDistanceToLane(Low + Third) < GetDistanceToLane(High - Third))
				{
					High = High - Third;
				}
				else
				{
					Low = Low + Third;
				}
			}
			const FVector::FReal ClosestT = 0.5 * (Low + High);
			if (GetDistanceToLane(ClosestT) >= LaneRoom)
			{
				continue;
			}
			const auto FindRoomBoundary = [&GetDistanceToLane, LaneRoom](FVector::FReal Inside, FVector::FReal Outside)
				{
					if (GetDistanceToLane(Outside) < LaneRoom)
					{
						return Outside;
					}
					for (int32 Step = 0; Step < NumSearchSteps; Step++)
					{
						const FVector::FReal Middle = 0.5 * (Inside + Outside);
						(GetDistanceToLane(Middle) < LaneRoom ? Inside : Outside) = Middle;
					}
					return Outside;
				};
			const FVector::FReal GapStartT = FindRoomBoundary(ClosestT, 0.);
			const FVector::FReal GapEndT = FindRoomBoundary(ClosestT, 1.);
			if (GapStartT >= GapEndT)
			{
				continue;
			}

			// Only where the edge is between heights that change linearly from StartT to EndT, as the edge's height does too.
			const auto AddGapBetweenHeights = [&Gaps, &EdgeStart, &EdgeEnd](const FVector::FReal StartT, const FVector::FReal EndT,
				const FVector::FReal LowZAtStart, const FVector::FReal LowZAtEnd, const FVector::FReal HighZAtStart, const FVector::FReal HighZAtEnd)
				{
					const FVector::FReal EdgeZAtStart = FMath::Lerp(EdgeStart.Z, EdgeEnd.Z, StartT);
					const FVector::FReal EdgeZAtEnd = FMath::Lerp(EdgeStart.Z, EdgeEnd.Z, EndT);
					FVector::FReal KeptStartAlpha = 0.;
					FVector::FReal KeptEndAlpha = 1.;
					const auto KeepWhereNotNegative = [&KeptStartAlpha, &KeptEndAlpha](const FVector::FReal ValueAtStart,
						const FVector::FReal ValueAtEnd)
						{
							if (ValueAtStart < 0. && ValueAtEnd < 0.)
							{
								KeptEndAlpha = -1.;
							}
							else if (ValueAtStart < 0.)
							{
								KeptStartAlpha = FMath::Max(KeptStartAlpha, ValueAtStart / (ValueAtStart - ValueAtEnd));
							}
							else if (ValueAtEnd < 0.)
							{
								KeptEndAlpha = FMath::Min(KeptEndAlpha, ValueAtStart / (ValueAtStart - ValueAtEnd));
							}
						};
					KeepWhereNotNegative(EdgeZAtStart - LowZAtStart, EdgeZAtEnd - LowZAtEnd);
					KeepWhereNotNegative(HighZAtStart - EdgeZAtStart, HighZAtEnd - EdgeZAtEnd);
					if (KeptStartAlpha < KeptEndAlpha)
					{
						Gaps.Emplace(FMath::Lerp(StartT, EndT, KeptStartAlpha), FMath::Lerp(StartT, EndT, KeptEndAlpha));
					}
				};

			// A vertical lane spans its whole height at a single 2D position.
			const FVector LaneDelta2D = LaneEnd2D - LaneStart2D;
			const FVector::FReal LaneLengthSquared = LaneDelta2D.SizeSquared();
			if (LaneLengthSquared <= UE_KINDA_SMALL_NUMBER)
			{
				const FVector::FReal LaneMinZ = FMath::Min(LaneStart.Z, LaneEnd.Z) - FloorHalfHeight;
				const FVector::FReal LaneMaxZ = FMath::Max(LaneStart.Z, LaneEnd.Z) + FloorHalfHeight;
				AddGapBetweenHeights(GapStartT, GapEndT, LaneMinZ, LaneMinZ, LaneMaxZ, LaneMaxZ);
				continue;
			}

			// Otherwise, near a part of the edge, the lane is at the heights of the part of it within LaneRoom of that part in 2D, as the agent
			// on it can be anywhere there, e.g. all of a short steep lane's. The gap is split into a few parts, and each takes all the heights
			// the lane can have near it: along the lane over the part's projection onto it, plus the most room left across, where the part is
			// closest to the lane. That can only be more than the lane's heights near any of its points, so no side is left inside the lane's
			// room, and with several parts, it isn't much more.
			const FVector::FReal LaneLength = FMath::Sqrt(LaneLengthSquared);
			const FVector LaneDirection2D = LaneDelta2D / LaneLength;
			const auto GetLaneZRangeNear = [&LaneStart, &LaneEnd, &LaneStart2D, &EdgeStart2D, &EdgeEnd2D, LaneDirection2D, LaneLength, LaneRoom](
				const FVector::FReal PartStartT, const FVector::FReal PartEndT)
				{
					const FVector PartStart2D = FMath::Lerp(EdgeStart2D, EdgeEnd2D, PartStartT) - LaneStart2D;
					const FVector PartEnd2D = FMath::Lerp(EdgeStart2D, EdgeEnd2D, PartEndT) - LaneStart2D;
					const FVector::FReal AlongAtStart = FVector::DotProduct(PartStart2D, LaneDirection2D);
					const FVector::FReal AlongAtEnd = FVector::DotProduct(PartEnd2D, LaneDirection2D);
					const FVector::FReal AcrossAtStart = FVector::CrossProduct(LaneDirection2D, PartStart2D).Z;
					const FVector::FReal AcrossAtEnd = FVector::CrossProduct(LaneDirection2D, PartEnd2D).Z;
					const FVector::FReal LeastAcross = AcrossAtStart * AcrossAtEnd <= 0.
						? 0. : FMath::Min(FMath::Abs(AcrossAtStart), FMath::Abs(AcrossAtEnd));
					const FVector::FReal RoomAlong = FMath::Sqrt(FMath::Max(0., FMath::Square(LaneRoom) - FMath::Square(LeastAcross)));
					const FVector::FReal ZAtRoomStart = FMath::Lerp(LaneStart.Z, LaneEnd.Z,
						FMath::Clamp((FMath::Min(AlongAtStart, AlongAtEnd) - RoomAlong) / LaneLength, 0., 1.));
					const FVector::FReal ZAtRoomEnd = FMath::Lerp(LaneStart.Z, LaneEnd.Z,
						FMath::Clamp((FMath::Max(AlongAtStart, AlongAtEnd) + RoomAlong) / LaneLength, 0., 1.));
					return TPair<FVector::FReal, FVector::FReal>(FMath::Min(ZAtRoomStart, ZAtRoomEnd), FMath::Max(ZAtRoomStart, ZAtRoomEnd));
				};
			constexpr int32 NumGapParts = 8;
			for (int32 PartIndex = 0; PartIndex < NumGapParts; PartIndex++)
			{
				const FVector::FReal PartStartT = FMath::Lerp(GapStartT, GapEndT, FVector::FReal(PartIndex) / NumGapParts);
				const FVector::FReal PartEndT = FMath::Lerp(GapStartT, GapEndT, FVector::FReal(PartIndex + 1) / NumGapParts);
				const TPair<FVector::FReal, FVector::FReal> PartLaneZ = GetLaneZRangeNear(PartStartT, PartEndT);
				AddGapBetweenHeights(PartStartT, PartEndT, PartLaneZ.Key - FloorHalfHeight, PartLaneZ.Key - FloorHalfHeight,
					PartLaneZ.Value + FloorHalfHeight, PartLaneZ.Value + FloorHalfHeight);
			}
		}

		Gaps.Sort([](const TPair<FVector::FReal, FVector::FReal>& A, const TPair<FVector::FReal, FVector::FReal>& B) { return A.Key < B.Key; });
		FVector::FReal PartStartT = 0.;
		for (const TPair<FVector::FReal, FVector::FReal>& Gap : Gaps)
		{
			if (Gap.Key > PartStartT)
			{
				AddEdgeNearAgentHeight(Edges, FMath::Lerp(EdgeStart, EdgeEnd, PartStartT), FMath::Lerp(EdgeStart, EdgeEnd, Gap.Key),
					AgentZ, FloorHalfHeight);
			}
			PartStartT = FMath::Max(PartStartT, Gap.Value);
		}
		if (PartStartT < 1.)
		{
			AddEdgeNearAgentHeight(Edges, FMath::Lerp(EdgeStart, EdgeEnd, PartStartT), EdgeEnd, AgentZ, FloorHalfHeight);
		}
	}

	void AddEdgeNearAgentHeight(FMassNavigationEdgesFragment& Edges, const FVector& EdgeStart, const FVector& EdgeEnd,
		const FVector::FReal AgentZ, const FVector::FReal FloorHalfHeight)
	{
		// Leaving out the lane of a nav link can split a side in more parts than there were sides.
		if (Edges.AvoidanceEdges.Num() >= FMassNavigationEdgesFragment::MaxEdgesCount)
		{
			return;
		}

		const FVector::FReal StartHeight = EdgeStart.Z - AgentZ;
		const FVector::FReal HeightDelta = EdgeEnd.Z - EdgeStart.Z;
		FVector::FReal StartT = 0.;
		FVector::FReal EndT = 1.;
		if (FMath::IsNearlyZero(HeightDelta))
		{
			if (FMath::Abs(StartHeight) > FloorHalfHeight)
			{
				return;
			}
		}
		else
		{
			const FVector::FReal BelowT = (-FloorHalfHeight - StartHeight) / HeightDelta;
			const FVector::FReal AboveT = (FloorHalfHeight - StartHeight) / HeightDelta;
			StartT = FMath::Max(StartT, FMath::Min(BelowT, AboveT));
			EndT = FMath::Min(EndT, FMath::Max(BelowT, AboveT));
			if (StartT >= EndT)
			{
				return;
			}
		}
		Edges.AvoidanceEdges.Add(FNavigationAvoidanceEdge(FMath::Lerp(EdgeStart, EdgeEnd, StartT), FMath::Lerp(EdgeStart, EdgeEnd, EndT)));
	}
}

UMassNavMeshNavigationBoundaryProcessor::UMassNavMeshNavigationBoundaryProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = (int32)EProcessorExecutionFlags::AllNetModes;

	bAutoRegisterWithProcessingPhases = true;
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Avoidance);
}

EProcessorExecutionFlags UMassNavMeshNavigationBoundaryProcessor::GetExecutionFlagsInternal(const TNotNull<const UObject*> Owner) const
{
	return UE::Mass::Navigation::PruneClientExecutionFlagIfNeeded(Owner, Super::GetExecutionFlagsInternal(Owner));
}

void UMassNavMeshNavigationBoundaryProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FAgentHeightFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	
	EntityQuery.AddRequirement<FMassNavMeshBoundaryFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassNavigationEdgesFragment>(EMassFragmentAccess::ReadWrite);	// to output edges for avoidance
}

void UMassNavMeshNavigationBoundaryProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	QUICK_SCOPE_CYCLE_COUNTER(UMassNavMeshNavigationBoundaryProcessor);

	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& Context)
	{
		TConstArrayView<FMassNavMeshShortPathFragment> ShortPathList = Context.GetFragmentView<FMassNavMeshShortPathFragment>();
		TConstArrayView<FMassMoveTargetFragment> MovementTargetList = Context.GetFragmentView<FMassMoveTargetFragment>();
		TConstArrayView<FAgentHeightFragment> AgentHeightList = Context.GetFragmentView<FAgentHeightFragment>();
		TConstArrayView<FAgentRadiusFragment> AgentRadiusList = Context.GetFragmentView<FAgentRadiusFragment>();

		TArrayView<FMassNavMeshBoundaryFragment> NavmeshBoundaryList = Context.GetMutableFragmentView<FMassNavMeshBoundaryFragment>();
		TArrayView<FMassNavigationEdgesFragment> EdgesList = Context.GetMutableFragmentView<FMassNavigationEdgesFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassNavMeshShortPathFragment& ShortPath = ShortPathList[EntityIt];
			const FMassMoveTargetFragment& MovementTarget = MovementTargetList[EntityIt];
			FMassNavMeshBoundaryFragment& NavmeshBoundary = NavmeshBoundaryList[EntityIt];
			FMassNavigationEdgesFragment& Edges = EdgesList[EntityIt];

			const FMassEntityHandle Entity = Context.GetEntity(EntityIt);

			// First check if we moved enough for an update.
			const FVector::FReal DeltaDistSquared = FVector::DistSquared(MovementTarget.Center, NavmeshBoundary.LastUpdatePosition);
			constexpr FVector::FReal UpdateDistanceThresholdSquared = FMath::Square(50.);

			bool bDisplayDebug = false;
#if WITH_MASSGAMEPLAY_DEBUG
			FColor EntityColor = FColor::Black;
			bDisplayDebug = UE::Mass::Debug::IsDebuggingEntity(Entity, &EntityColor);

			if (bDisplayDebug)
			{
				// Draw LastUpdatePosition
				const FVector ZOffset(0,0,10);
				constexpr float Radius = 5.f;
				UE_VLOG_WIRECIRCLE(this, LogMassNavMeshNavigation, Verbose, NavmeshBoundary.LastUpdatePosition + ZOffset,
					FVector(0,0,1), Radius, FColor::Blue, TEXT("Boundary update"));
			}
#endif // WITH_MASSGAMEPLAY_DEBUG

			// A new short path has its own sides, e.g. a walk after a nav link, whose lane has none, so it updates them too, without waiting for
			// the move target to move. Like an update after the move target moved, its sides start one point before where the last one ended.
			// Avoidance works in 2D, so only the sides near the agent's height count, which change as the agent changes height, even over a
			// short vertical link. They are updated well before the agent gets out of the height they were made for.
			// That height is the path's where the agent has got to along it, at navmesh height like the sides, rather than the transform's,
			// which can be the capsule's center, e.g. as copied by UMassCapsuleTransformToMassTranslator.
			FVector::FReal AgentZ = NavmeshBoundary.LastUpdateAgentZ;
			if (ShortPath.NumPoints >= 2)
			{
				uint8 SegmentIndex = 0;
				while (SegmentIndex + 2 < ShortPath.NumPoints && ShortPath.Points[SegmentIndex + 1].Distance.Get() < ShortPath.EntityProgressDistance)
				{
					SegmentIndex++;
				}
				const FMassNavMeshPathPoint& SegmentStart = ShortPath.Points[SegmentIndex];
				const FMassNavMeshPathPoint& SegmentEnd = ShortPath.Points[SegmentIndex + 1];
				const float SegmentLength = SegmentEnd.Distance.Get() - SegmentStart.Distance.Get();
				const float SegmentT = SegmentLength > UE_KINDA_SMALL_NUMBER
					? FMath::Clamp((ShortPath.EntityProgressDistance - SegmentStart.Distance.Get()) / SegmentLength, 0.f, 1.f) : 1.f;
				AgentZ = FMath::Lerp(SegmentStart.Position.Z, SegmentEnd.Position.Z, SegmentT);
			}
			// Without an agent height, half of FAgentHeightFragment's default.
			constexpr FVector::FReal DefaultFloorHalfHeight = 90.;
			const FVector::FReal FloorHalfHeight = AgentHeightList.IsEmpty() ? DefaultFloorHalfHeight : 0.5 * AgentHeightList[EntityIt].Height;
			// Room left around a nav link's lane, for the agent to get through. Without an agent radius, FAgentRadiusFragment's default.
			constexpr FVector::FReal DefaultAgentRadius = 40.;
			// BH-RULE: Sides beyond LaneRoom of a nav link lane are real navmesh walls that avoidance should keep the agent away from.
			const FVector::FReal LaneRoom = 2. * (AgentRadiusList.IsEmpty() ? DefaultAgentRadius : AgentRadiusList[EntityIt].Radius);
			const bool bNewShortPath = ShortPath.RequestSerial != NavmeshBoundary.LastShortPathRequestSerial;
			const bool bChangedHeight = FMath::Abs(AgentZ - NavmeshBoundary.LastUpdateAgentZ) >= 0.5 * FloorHalfHeight;
			// The sides are made from the agent's segment on, see below, so that they follow it even while the move target waits.
			const bool bChangedSegment = ShortPath.EntityReachedSegmentIndex != NavmeshBoundary.LastUpdateReachedSegmentIndex;
			if (DeltaDistSquared < UpdateDistanceThresholdSquared && !bNewShortPath && !bChangedHeight && !bChangedSegment)
			{
				// Not moved enough
				continue;
			}

			NavmeshBoundary.LastUpdatePosition = MovementTarget.Center;
			NavmeshBoundary.LastShortPathRequestSerial = ShortPath.RequestSerial;
			NavmeshBoundary.LastUpdateAgentZ = AgentZ;
			NavmeshBoundary.LastUpdateReachedSegmentIndex = ShortPath.EntityReachedSegmentIndex;
			Edges.AvoidanceEdges.Reset();

			if (ShortPath.NumPoints < 2)
			{
				// Nothing to do
				continue;
			}

			// Make environment edges from the short path.
			Edges.bExtrudedEdges = true;
			// From the segment before the last one the agent has reached on, then the ones before, so that where leaving out the lanes of nav
			// links splits sides into more parts than the fragment holds, those left out are behind the agent, or else furthest ahead.
			const int32 NumSectors = ShortPath.NumPoints - 1;
			const int32 FirstSectorIndex = FMath::Clamp<int32>(ShortPath.EntityReachedSegmentIndex - 1, 0, NumSectors - 1);
			for (int32 SectorOrder = 0; SectorOrder < NumSectors; SectorOrder++)
			{
				const int32 Index = (FirstSectorIndex + SectorOrder) % NumSectors;
				const FMassNavMeshPathPoint& Portal = ShortPath.Points[Index];
				const FMassNavMeshPathPoint& NextPortal = ShortPath.Points[Index+1];

				// If the points are too close, just ignore the edges.

				// Along a nav link, or between the two portals of a section boundary that were both kept, the corridor has no sides.
				if (Portal.bNoBoundaryToNext)
				{
					continue;
				}

				// A portal the corridor collapsed to a point, as FNavCorridor can where it keeps a short sector convex at a sharp turn, e.g. a short
				// step back after a nav link, has no sides. Between two of them, the sides lie along the path, so there are none. Next to a wide
				// one, the sides are real but close in on the path at the collapsed end, so they stop the agent's room short of it, for the agent
				// to get through.
				const auto IsCollapsedPortal = [](const FMassNavMeshPathPoint& Point)
					{
						return FVector::DistSquared2D(Point.Left, Point.Right) <= 1.;
					};
				const bool bPortalCollapsed = IsCollapsedPortal(Portal);
				const bool bNextPortalCollapsed = IsCollapsedPortal(NextPortal);
				if (bPortalCollapsed && bNextPortalCollapsed)
				{
					continue;
				}
				const auto StopShortOf = [LaneRoom](const FVector& From, const FVector& CollapsedEnd)
					{
						const FVector::FReal Length = FVector::Dist2D(From, CollapsedEnd);
						return Length > LaneRoom ? FMath::Lerp(From, CollapsedEnd, 1. - LaneRoom / Length) : From;
					};
				const FVector PortalLeft = bPortalCollapsed ? StopShortOf(NextPortal.Left, Portal.Left) : Portal.Left;
				const FVector PortalRight = bPortalCollapsed ? StopShortOf(NextPortal.Right, Portal.Right) : Portal.Right;
				const FVector NextPortalLeft = bNextPortalCollapsed ? StopShortOf(Portal.Left, NextPortal.Left) : NextPortal.Left;
				const FVector NextPortalRight = bNextPortalCollapsed ? StopShortOf(Portal.Right, NextPortal.Right) : NextPortal.Right;

				if (!(NextPortalLeft - PortalLeft).IsNearlyZero())
				{
					// Left side: reverse start and end to keep the normal inside.
					UE::MassNavigation::Private::AddEdgeOutsideNavLinkLanes(Edges, ShortPath, Index, NextPortalLeft, PortalLeft, AgentZ,
						FloorHalfHeight, LaneRoom);
				}

				if (!(PortalRight - NextPortalRight).IsNearlyZero())
				{
					UE::MassNavigation::Private::AddEdgeOutsideNavLinkLanes(Edges, ShortPath, Index, PortalRight, NextPortalRight, AgentZ,
						FloorHalfHeight, LaneRoom);
				}
			}
		}
	});
}
