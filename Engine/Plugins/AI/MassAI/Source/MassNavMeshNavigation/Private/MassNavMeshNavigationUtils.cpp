// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNavMeshNavigationUtils.h"
#include "Mass/EntityView.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "NavCorridor.h"
#include "NavigationData.h"
#include "NavMesh/NavMeshPath.h"
#include "Translators/MassTransformHeightAboveFeetFragment.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::MassNavigation::Private
{
	/** Distance within which a section boundary can share one portal, see AppendSectionPortals, and so how close path points are the same place. */
	constexpr double SameLocationTolerance = 1.;

	/** Whether two locations are within SameLocationTolerance of each other on each axis, or on each horizontal one when bIgnoreHeight. */
	bool IsSameLocation(const FVector& A, const FVector& B, const bool bIgnoreHeight = false)
	{
		return FMath::Abs(A.X - B.X) <= SameLocationTolerance && FMath::Abs(A.Y - B.Y) <= SameLocationTolerance
			&& (bIgnoreHeight || FMath::Abs(A.Z - B.Z) <= SameLocationTolerance);
	}

	/** Distance from a point of the short path that is close enough to it, like to the end of the path. */
	FVector::FReal GetPointNearDistance(const FMassNavMeshShortPathFragment& ShortPath)
	{
		return FMath::Max(ShortPath.EndReachedDistance, FMassNavMeshShortPathFragment::UpdatePointBlockDistance);
	}

	/**
	 * Whether the agent is near the height of a point of the short path at the end of a vertical link, i.e. a link lane steeper than 45 degrees,
	 * where the point's 2D position says nothing of how far up the agent is. Always true at the end of any other segment, including a walk up
	 * a navmesh slope that steep.
	 */
	bool IsAgentAtVerticalLinkPointHeight(const FMassNavMeshShortPathFragment& ShortPath, const uint8 PointIndex, const FVector& EntityLocation)
	{
		const FMassNavMeshPathPoint& PrevPoint = ShortPath.Points[PointIndex - 1];
		const FVector& Position = ShortPath.Points[PointIndex].Position;
		const FVector SegmentDelta = Position - PrevPoint.Position;
		return !PrevPoint.bNavLinkToNext || FMath::Abs(SegmentDelta.Z) <= SegmentDelta.Size2D()
			|| FMath::Abs(EntityLocation.Z - Position.Z) <= GetPointNearDistance(ShortPath);
	}

	/**
	 * Whether the agent has passed a point of the short path with no turn there to halve, see HasAgentPassedPoint: either at or past the
	 * portal there, within its sides, or past the end of the segment leading to it.
	 */
	bool HasAgentPassedPointAlongSegment(const FMassNavMeshShortPathFragment& ShortPath, const uint8 PointIndex, const FVector& EntityLocation)
	{
		if (!IsAgentAtVerticalLinkPointHeight(ShortPath, PointIndex, EntityLocation))
		{
			return false;
		}

		const FMassNavMeshPathPoint& Point = ShortPath.Points[PointIndex];
		const FMassNavMeshPathPoint& PrevPoint = ShortPath.Points[PointIndex - 1];

		const FVector SegmentDelta = Point.Position - PrevPoint.Position;
		const FVector::FReal SegmentLength = SegmentDelta.Size();
		// At the spot of the point before, e.g. the second of two boundary portals kept at a link end, the point is passed with that one,
		// wherever the agent has got to since.
		if (SegmentLength <= 1.)
		{
			return true;
		}
		const FVector::FReal DistanceAlongSegment = SegmentLength > UE_KINDA_SMALL_NUMBER
			? FVector::DotProduct(EntityLocation - PrevPoint.Position, SegmentDelta / SegmentLength) : 0.;
		// Past the end of the segment, the agent is past the point, but only near the path there: within the portal's reach across it, plus a
		// little, or, with no segment in 2D to be across, e.g. at the end of a vertical link, within that of the point.
		if (SegmentLength <= UE_KINDA_SMALL_NUMBER || DistanceAlongSegment >= SegmentLength - 1.)
		{
			const FVector Segment2D = SegmentDelta * FVector(1., 1., 0.);
			const FVector Across = Segment2D.Size() > 1. ? FVector(-Segment2D.Y, Segment2D.X, 0.).GetSafeNormal() : FVector::ZeroVector;
			const FVector EntityOffset2D = (EntityLocation - Point.Position) * FVector(1., 1., 0.);
			const FVector LeftOffset2D = (Point.Left - Point.Position) * FVector(1., 1., 0.);
			const FVector RightOffset2D = (Point.Right - Point.Position) * FVector(1., 1., 0.);
			const FVector::FReal Slack = FMath::Max<FVector::FReal>(FMassNavMeshShortPathFragment::UpdatePointBlockDistance,
				GetPointNearDistance(ShortPath));
			if (Across.IsZero())
			{
				return EntityOffset2D.Size() <= FMath::Max(LeftOffset2D.Size(), RightOffset2D.Size()) + Slack;
			}
			const FVector::FReal EntityAcross = FVector::DotProduct(EntityOffset2D, Across);
			const FVector::FReal LeftAcross = FVector::DotProduct(LeftOffset2D, Across);
			const FVector::FReal RightAcross = FVector::DotProduct(RightOffset2D, Across);
			return EntityAcross >= FMath::Min3(LeftAcross, RightAcross, 0.) - Slack
				&& EntityAcross <= FMath::Max3(LeftAcross, RightAcross, 0.) + Slack;
		}

		// The portal can lie along the segment, at a near U-turn, so being by the portal says nothing of how far along the segment the agent
		// is. An agent that passes short of the point around a turn is near its end, so one in the first half of the segment hasn't.
		if (DistanceAlongSegment < 0.5 * SegmentLength)
		{
			return false;
		}

		const FVector::FReal NearDistance = GetPointNearDistance(ShortPath);

		// An agent lagging behind the move target around a sharp turn can pass short of the point, so it only has to get near the portal,
		// but no more than half the portal's width, so that a large end of path distance doesn't reach across to another part of the path,
		// and no more than half the segment into the point, so that an agent at the start of a short one, e.g. a nav link, isn't at its end.
		const FVector Side2D = (Point.Left - Point.Right) * FVector(1., 1., 0.);
		const FVector::FReal ReachSlack = FMath::Min3(0.5 * SegmentLength, 0.5 * Side2D.Size(),
			FMath::Max(FMassNavMeshShortPathFragment::UpdatePointBlockDistance, NearDistance));
		const FVector EntityOffset2D = (EntityLocation - Point.Position) * FVector(1., 1., 0.);
		const FVector SideDirection = Side2D.GetSafeNormal();
		if (SideDirection.IsZero())
		{
			return EntityOffset2D.SizeSquared() <= FMath::Square(ReachSlack);
		}

		// Measured across the portal itself rather than along the path tangent, which at a near U-turn lies almost along the segment before.
		FVector PortalForward(SideDirection.Y, -SideDirection.X, 0.);
		if (FVector::DotProduct(PortalForward, SegmentDelta) < 0.)
		{
			PortalForward = -PortalForward;
		}
		if (FVector::DotProduct(EntityOffset2D, PortalForward) < -ReachSlack)
		{
			return false;
		}

		// The portal can be clipped by the navmesh on one side more than the other, so each side is checked against its own width.
		const FVector::FReal EntitySideOffset = FVector::DotProduct(EntityOffset2D, SideDirection);
		const FVector::FReal LeftSideOffset = FVector::DotProduct((Point.Left - Point.Position) * FVector(1., 1., 0.), SideDirection);
		const FVector::FReal RightSideOffset = FVector::DotProduct((Point.Right - Point.Position) * FVector(1., 1., 0.), SideDirection);
		return EntitySideOffset <= LeftSideOffset + ReachSlack && EntitySideOffset >= RightSideOffset - ReachSlack;
	}
}

namespace UE::MassNavigation
{
	bool ActivateActionStand(const UObject* Requester,
							 const FMassEntityHandle Entity,
							 const float DesiredSpeed,
							 FMassMoveTargetFragment& InOutMoveTarget,
							 FMassNavMeshShortPathFragment& OutShortPath)
	{
		OutShortPath.Reset();
		// The points are gone, e.g. the corridor sides the boundary processor made from them.
		OutShortPath.RequestSerial++;
		InOutMoveTarget.DistanceToGoal = 0.f;
		InOutMoveTarget.EntityDistanceToGoal = FMassMoveTargetFragment::UnsetDistance;
		InOutMoveTarget.DesiredSpeed.Set(0.f);
		
		if (!ensureMsgf(InOutMoveTarget.GetCurrentAction() == EMassMovementAction::Stand,
				TEXT("Expecting action 'Stand': Invalid action %s."), *UEnum::GetDisplayValueAsText(InOutMoveTarget.GetCurrentAction()).ToString()))
		{
			return false;
		}
		
		InOutMoveTarget.IntentAtGoal = EMassMovementAction::Stand;
		InOutMoveTarget.DesiredSpeed.Set(DesiredSpeed);
		
		UE_VLOG_UELOGF(Requester, LogMassNavigation, Log, "Entity [%ls] successfully requested %ls.", *Entity.DebugGetDescription(), *InOutMoveTarget.ToString());

		return true;
	}

	bool ActivateActionAnimate(const UObject* Requester,
						       const FMassEntityHandle Entity,
						       FMassMoveTargetFragment& MoveTarget)
	{
		MoveTarget.DistanceToGoal = 0.f;
		MoveTarget.EntityDistanceToGoal = FMassMoveTargetFragment::UnsetDistance;
		MoveTarget.DesiredSpeed.Set(0.f);

		if (!ensureMsgf(MoveTarget.GetCurrentAction() == EMassMovementAction::Animate, TEXT("Expecting action 'Animate': Invalid action %u"), EnumToUnderlyingType(MoveTarget.GetCurrentAction())))
		{
			return false;
		}

		MoveTarget.IntentAtGoal = EMassMovementAction::Stand;

		UE_VLOG_UELOGF(Requester, LogMassNavigation, Log, "Entity [%ls] successfully requested %ls", *Entity.DebugGetDescription(), *MoveTarget.ToString());

		return true;
	}

	bool CanShareBoundaryPortal(const FVector& LeftA, const FVector& RightA, const FVector& LeftB, const FVector& RightB)
	{
		return FVector::DotProduct((LeftA - RightA).GetSafeNormal2D(), (LeftB - RightB).GetSafeNormal2D()) > 0.5;
	}

	/** Whether both sides of NextPortal are no further back along the path than those of Portal, so the corridor between them doesn't fold over. */
	static bool AreSidesInPathOrder(const FNavCorridorPortal& Portal, const FNavCorridorPortal& NextPortal)
	{
		const FVector Forward = (NextPortal.Location - Portal.Location).GetSafeNormal2D();
		return FVector::DotProduct(NextPortal.Left - Portal.Left, Forward) >= 0.
			&& FVector::DotProduct(NextPortal.Right - Portal.Right, Forward) >= 0.;
	}

	float GetTransformHeightAboveFeet(const FMassTransformHeightAboveFeetFragment* HeightAboveFeet)
	{
		return HeightAboveFeet ? HeightAboveFeet->Height : 0.f;
	}

	FVector GetAgentFeetLocation(const FMassEntityView& EntityView, const FVector& TransformLocation)
	{
		return GetAgentFeetLocation(EntityView.GetFragmentDataPtr<FMassTransformHeightAboveFeetFragment>(), TransformLocation);
	}

	FVector GetAgentFeetLocation(const FMassTransformHeightAboveFeetFragment* HeightAboveFeet, const FVector& TransformLocation)
	{
		return TransformLocation - FVector(0., 0., GetTransformHeightAboveFeet(HeightAboveFeet));
	}

	bool HasAgentPassedPoint(const FMassNavMeshShortPathFragment& ShortPath, const uint8 PointIndex, const FVector& EntityLocation,
		const float MoveTargetPastPointDistance)
	{
		if (!Private::IsAgentAtVerticalLinkPointHeight(ShortPath, PointIndex, EntityLocation))
		{
			return false;
		}
		if (PointIndex + 1 >= ShortPath.NumPoints)
		{
			return Private::HasAgentPassedPointAlongSegment(ShortPath, PointIndex, EntityLocation);
		}

		const FMassNavMeshPathPoint& Point = ShortPath.Points[PointIndex];
		const FVector In2D = (Point.Position - ShortPath.Points[PointIndex - 1].Position) * FVector(1., 1., 0.);
		const FVector Out2D = (ShortPath.Points[PointIndex + 1].Position - Point.Position) * FVector(1., 1., 0.);
		const FVector::FReal InLength = In2D.Size();
		const FVector::FReal OutLength = Out2D.Size();
		// Turning right back, the halfway line is undefined. Close to that, at a near U-turn, it still tells the way back from the way in,
		// running back between them, so it is the gate up to almost a full turn.
		constexpr FVector::FReal MinHalfwaySize = 0.001;
		if (InLength <= 1. || OutLength <= 1.)
		{
			return Private::HasAgentPassedPointAlongSegment(ShortPath, PointIndex, EntityLocation);
		}
		const FVector InDirection = In2D / InLength;
		const FVector OutDirection = Out2D / OutLength;
		const FVector Halfway = InDirection + OutDirection;
		const FVector::FReal HalfwaySize = Halfway.Size();
		if (HalfwaySize <= MinHalfwaySize)
		{
			return Private::HasAgentPassedPointAlongSegment(ShortPath, PointIndex, EntityLocation);
		}

		const FVector GateNormal = Halfway / HalfwaySize;
		const FVector EntityOffset2D = (EntityLocation - Point.Position) * FVector(1., 1., 0.);
		if (FVector::DotProduct(EntityOffset2D, GateNormal) < 0.)
		{
			return false;
		}
		// At a turn sharper than a right angle, give or take, the gate runs back close to the segment into the point, so the start of that
		// segment can be past it, for an agent still on it, i.e. nearer it than the segment out of the point. At a wider turn, the gate leans
		// away from it, so the whole segment is short of the gate.
		const bool bSharpTurn = FVector::DotProduct(InDirection, OutDirection) < -0.1;
		const FVector& PrevPosition = ShortPath.Points[PointIndex - 1].Position;
		const FVector& NextPosition = ShortPath.Points[PointIndex + 1].Position;
		const FVector Entity2D = EntityLocation * FVector(1., 1., 0.);
		const bool bNearerWayOut = FMath::PointDistToSegmentSquared(Entity2D, Point.Position * FVector(1., 1., 0.), NextPosition * FVector(1., 1., 0.))
			< FMath::PointDistToSegmentSquared(Entity2D, PrevPosition * FVector(1., 1., 0.), Point.Position * FVector(1., 1., 0.));
		if (bSharpTurn && !bNearerWayOut && FVector::DotProduct(EntityOffset2D, InDirection) < -0.5 * InLength)
		{
			return false;
		}

		// Along the gate, toward the inside of the turn. Outward, the agent can be pushed around the outside of the turn, as far as the
		// portal reaches. Inward, steering cuts the turn, e.g. one that is held back has it head straight for its move target. At a turn up
		// to a right angle, or nearer the segment out of the point, the inside past the gate, as far as that segment is long, is on the way
		// on, so it counts whatever the move target does: a move target held until the agent passes the point can't be what lets it pass.
		// Nearer the segment into a sharper turn, where the inside is across from that segment, only as far as the move target is past the
		// point.
		const FVector GateInward = FVector::CrossProduct(InDirection, OutDirection).Z >= 0.
			? FVector(-GateNormal.Y, GateNormal.X, 0.) : FVector(GateNormal.Y, -GateNormal.X, 0.);
		const FVector::FReal LeftAlongGate = FVector::DotProduct((Point.Left - Point.Position) * FVector(1., 1., 0.), GateInward);
		const FVector::FReal RightAlongGate = FVector::DotProduct((Point.Right - Point.Position) * FVector(1., 1., 0.), GateInward);
		const FVector::FReal ReachSlack = FMath::Min3(0.5 * InLength, 0.5 * OutLength,
			FMath::Max<FVector::FReal>(FMassNavMeshShortPathFragment::UpdatePointBlockDistance, Private::GetPointNearDistance(ShortPath)));
		const FVector::FReal CornerCut = MoveTargetPastPointDistance > 0.f ? MoveTargetPastPointDistance + ShortPath.EndReachedDistance : 0.;
		const FVector::FReal InsideLimit = FMath::Max3(FMath::Max3(LeftAlongGate, RightAlongGate, 0.) + ReachSlack, CornerCut,
			bSharpTurn && !bNearerWayOut ? 0. : OutLength);
		const FVector::FReal OutsideLimit = FMath::Min3(LeftAlongGate, RightAlongGate, 0.) - ReachSlack;
		const FVector::FReal EntityAlongGate = FVector::DotProduct(EntityOffset2D, GateInward);
		return EntityAlongGate >= OutsideLimit && EntityAlongGate <= InsideLimit;
	}

	int32 GetLastSegmentStartIndex(const FMassNavMeshShortPathFragment& ShortPath, const uint8 PointIndex)
	{
		check(PointIndex > 0);
		const FVector& Position = ShortPath.Points[PointIndex].Position;
		int32 SegmentStartIndex = PointIndex - 1;
		// Both boundary portals can be kept that close, when they can't be shared, see AppendSectionPortals, and at another height.
		while (SegmentStartIndex > 0 && Private::IsSameLocation(ShortPath.Points[SegmentStartIndex].Position, Position, /*bIgnoreHeight*/true))
		{
			SegmentStartIndex--;
		}
		return SegmentStartIndex;
	}

	int32 GetWayInSegmentStartIndex(const FMassNavMeshShortPathFragment& ShortPath, const uint8 PointIndex)
	{
		// Where the last segment only joins two portals kept apart at a section boundary, see AppendSectionPortals, which belongs to neither
		// section, the agent comes along the segment before it.
		const int32 LastSegmentStartIndex = GetLastSegmentStartIndex(ShortPath, PointIndex);
		const FMassNavMeshPathPoint& LastSegmentStartPoint = ShortPath.Points[LastSegmentStartIndex];
		const bool bLastSegmentJoinsKeptPortals = LastSegmentStartIndex > 0 && LastSegmentStartPoint.bNoBoundaryToNext
			&& !LastSegmentStartPoint.bNavLinkToNext;
		return bLastSegmentJoinsKeptPortals ? LastSegmentStartIndex - 1 : LastSegmentStartIndex;
	}

	// BH-RULE: EntityLocation is the agent's feet: the caller takes the transform's height above the feet off it, see
	// BH-RULE: GetTransformHeightAboveFeet, so comparing its height with path point heights is intended.
	FMassNavMeshUpdatePointReach GetUpdatePointReach(const FMassNavMeshShortPathFragment& ShortPath, const FVector& EntityLocation,
		const uint8 UpdatePointIndex, const uint8 ClosestSegmentIndex, const float ClosestDistanceSquare)
	{
		// The agent has reached the update point when it is within the reach radius, or past it along the last segment into it. Like the
		// actor's check against its current segment, only that segment counts: next to an earlier corner, the projection used
		// for EntityDistanceToGoal can run past the end of that corner's segment. An agent with FMassOffLODTag only gets there
		// when UMassOffLODNavigationProcessor snaps it onto the move target, on frames its chunk ticks, and any other one is
		// steered there whatever its LOD, as the steering and movement processors only skip entities with that tag.
		// Points can coincide with the update point, so the closest segment can be any of those ending at it.
		// Measured in 2D like the reach radius, so that a height difference on a slope can't count as being past the point.
		const FVector& UpdatePosition = ShortPath.Points[UpdatePointIndex].Position;
		const int32 LastSegmentStartIndex = GetLastSegmentStartIndex(ShortPath, UpdatePointIndex);
		const FVector& LastSegmentStart = ShortPath.Points[LastSegmentStartIndex].Position;
		const FVector LastSegmentDirection2D = (UpdatePosition - LastSegmentStart).GetSafeNormal2D();
		// Where the path doubles back over itself, an earlier segment can be as close as the last one, so a tie counts too, but
		// only once the agent's progress has reached the last segment, so that an earlier pass over the same ground doesn't count.
		const bool bAgentOnLastSegment = ClosestSegmentIndex >= LastSegmentStartIndex
			|| (FMath::PointDistToSegmentSquared(EntityLocation, LastSegmentStart, UpdatePosition) <= ClosestDistanceSquare + 1.f
				&& ShortPath.Points[LastSegmentStartIndex].Distance.Get() <= ShortPath.EntityProgressDistance + 1.f);
		// Being past the point only counts within the corridor there, so that an agent pushed far to the side isn't taken as
		// having reached it. Navmesh clipping can make one side of the portal narrower than the other, so each side is checked
		// against its own width.
		// Where a section boundary keeps both of its portals at a sharp turn, the one of the nav link can lie along the last
		// segment and give no width across it, so each side takes the widest of the portals at the update point.
		const FVector EntityOffset2D = (EntityLocation - UpdatePosition) * FVector(1., 1., 0.);
		const FVector::FReal EntitySideOffset = FVector::CrossProduct(LastSegmentDirection2D, EntityOffset2D).Z;
		// A side clipped right at the update point has no width, so the agent only gets the width of a side it is on.
		const auto GetWidthOnEntitySide = [EntitySideOffset](const FVector::FReal SideOffset)
			{
				return EntitySideOffset * SideOffset > 0. ? FMath::Abs(SideOffset) : 0.;
			};
		// The reach radius doesn't widen it, as being within it is checked on its own, by distance to the point.
		FVector::FReal SideLimit = 0.;
		for (int32 PointIndex = LastSegmentStartIndex + 1; PointIndex <= UpdatePointIndex; PointIndex++)
		{
			const FMassNavMeshPathPoint& PointAtUpdate = ShortPath.Points[PointIndex];
			const FVector::FReal LeftSideOffset = FVector::CrossProduct(LastSegmentDirection2D,
				(PointAtUpdate.Left - UpdatePosition) * FVector(1., 1., 0.)).Z;
			const FVector::FReal RightSideOffset = FVector::CrossProduct(LastSegmentDirection2D,
				(PointAtUpdate.Right - UpdatePosition) * FVector(1., 1., 0.)).Z;
			SideLimit = FMath::Max3(SideLimit, GetWidthOnEntitySide(LeftSideOffset), GetWidthOnEntitySide(RightSideOffset));
		}
		// The ends of a vertical link share a 2D position, so for the end of one, the agent's height, which follows the move
		// target's, also has to have caught up.
		// Height smoothing only approaches a height it can't pass, so the reach height allows for the block distance, see
		// FMassNavMeshShortPathFragment::UpdatePointReachHeight. After a vertical link into the point, even for the start
		// of another link, that is capped at half its height, so that an agent still at the start of a short one doesn't count
		// as at its end, and at the end of path distance, so that one partway up a tall one doesn't either.
		// A link steeper than 45 degrees counts as vertical, even with its ends slightly apart in 2D, but a walk up a navmesh slope that
		// steep doesn't, as its portals tell where along it the agent is. Only the last link into the point counts, as one before it, e.g.
		// another vertical link at the same 2D position, is behind the agent.
		FVector::FReal VerticalLinkHeight = 0.;
		for (int32 PointIndex = UpdatePointIndex - 1; PointIndex >= LastSegmentStartIndex; PointIndex--)
		{
			if (!ShortPath.Points[PointIndex].bNavLinkToNext)
			{
				continue;
			}
			const FVector& Position = ShortPath.Points[PointIndex].Position;
			const FVector::FReal HeightDifference = FMath::Abs(Position.Z - UpdatePosition.Z);
			if (HeightDifference > FVector::Dist2D(Position, UpdatePosition))
			{
				VerticalLinkHeight = HeightDifference;
			}
			break;
		}
		FVector::FReal ReachHeight = ShortPath.UpdatePointReachHeight;
		bool bReachHeightIsHalfLink = false;
		if (VerticalLinkHeight > UE_KINDA_SMALL_NUMBER)
		{
			ReachHeight = FMath::Min3(ReachHeight, 0.5 * VerticalLinkHeight,
				FMath::Max<FVector::FReal>(ShortPath.EndReachedDistance, FMassNavMeshShortPathFragment::UpdatePointBlockDistance));
			bReachHeightIsHalfLink = ReachHeight >= 0.5 * VerticalLinkHeight;
		}
		// Capped at half the link, the agent has to be past its middle, not at it.
		const FVector::FReal HeightOffset = FMath::Abs(EntityLocation.Z - UpdatePosition.Z);
		const bool bAgentAtUpdatePointHeight = bReachHeightIsHalfLink ? HeightOffset < ReachHeight : HeightOffset <= ReachHeight;
		// At the end of a vertical link, the last horizontal segment leads to its bottom, not to the point, or is the link
		// itself, steeper than a walkable slope, so it says nothing of where past the point is.
		const bool bHorizontalApproach = !LastSegmentDirection2D.IsZero() && VerticalLinkHeight <= 1.;
		const bool bAgentPastUpdatePoint = bHorizontalApproach
			&& bAgentOnLastSegment
			&& FVector::DotProduct(EntityOffset2D, LastSegmentDirection2D) >= 0.
			&& FMath::Abs(EntitySideOffset) <= SideLimit;
		// With no horizontal segment into the update point, e.g. when the path starts at the bottom of a vertical link, or at
		// the end of one, the agent can't be past it, so it reaches it within a small 2D distance of it instead, as the agent
		// can stand a little off a 2D position it can't get past.
		// At the end of the path, e.g. the end of a link the path ends with, steering slows the agent down to stop there,
		// so it can settle just short of it, within the block distance, where it no longer counts as making progress either,
		// but no further than the end of path distance, nor than half the last segment, so that it isn't at a short link's end
		// from its start, though at least a unit, so that it isn't required to stand exactly on the point with no end of path distance.
		// Before the end of the path, i.e. on a partial short path, the end of path distance doesn't apply.
		const FVector::FReal NearRadius = ShortPath.bPartialResult
			? FMassNavMeshShortPathFragment::UpdatePointBlockDistance
			: FMath::Clamp<FVector::FReal>(ShortPath.EndReachedDistance, 1., FMassNavMeshShortPathFragment::UpdatePointBlockDistance);
		const float ReachRadius = !bHorizontalApproach
			? FMath::Max<FVector::FReal>(ShortPath.UpdatePointReachRadius, NearRadius)
			: ShortPath.bPartialResult
				? ShortPath.UpdatePointReachRadius
				: FMath::Max<FVector::FReal>(ShortPath.UpdatePointReachRadius,
					FMath::Min(NearRadius, 0.5 * FVector::Dist2D(LastSegmentStart, UpdatePosition)));
		// Like the actor's acceptance radius, which it checks against the end of its current segment, the reach radius only
		// counts on the way into the point, so that an earlier pass close to it doesn't count. That is the last segment, and the one before it
		// where that only joins two portals kept apart, see GetWayInSegmentStartIndex, as the agent comes along it, e.g. into the acceptance
		// radius of a link start.
		const int32 WayInSegmentStartIndex = GetWayInSegmentStartIndex(ShortPath, UpdatePointIndex);
		const bool bAgentOnWayIn = bAgentOnLastSegment
			|| (WayInSegmentStartIndex < LastSegmentStartIndex && ClosestSegmentIndex >= WayInSegmentStartIndex);
		const bool bAgentWithinReachRadius = bAgentOnWayIn
			&& FVector::DistSquared2D(EntityLocation, UpdatePosition) <= FMath::Square(ReachRadius);
		// Arrival is in 2D, within the reach radius, and at the point's height, within the reach height, rather than in 3D. At the end of the
		// path, each is at least the end of path distance, e.g. a link end that ends it is reached within the larger of that and about half the
		// agent's height. A destination dropped for overlapping that link end is a unit away from it in 2D, and within the end of path distance
		// in height, so arriving at the link end is arriving at the destination too.
		// BH-RULE: Arrival at an update point, including a link end that ends the path, is in 2D plus a height tolerance, not in 3D, by design.
		const bool bAgentReachedUpdatePoint = !ShortPath.bAgentMustReachUpdatePoint
			|| (bAgentAtUpdatePointHeight && (bAgentPastUpdatePoint || bAgentWithinReachRadius));

		FMassNavMeshUpdatePointReach Reach;
		Reach.bReached = bAgentReachedUpdatePoint;
		Reach.LastSegmentDirection2D = LastSegmentDirection2D;
		Reach.VerticalLinkHeight = VerticalLinkHeight;
		Reach.bAgentAtUpdatePoint2D = bAgentPastUpdatePoint || bAgentWithinReachRadius;
		return Reach;
	}

	bool IsPathEndNearEarlierPart(TConstArrayView<FNavCorridorPortal> Portals, const float EndReachedDistance)
	{
		if (Portals.Num() < 3)
		{
			return false;
		}

		// Along a segment, the way to the end along the path grows by as much as the agent goes back along it, while the straight line
		// grows by less, at a rate that keeps increasing, so the way is the most longer than UE_SQRT_2 times the line where the line from
		// the end meets the segment at 45 degrees, or the nearest point of the segment to that within EndReachedDistance of the end. A unit
		// of margin keeps a right angle turn, where that is exactly UE_SQRT_2, from counting.
		const FVector& EndPosition = Portals.Last().Location;
		FVector::FReal PathDistanceToSegmentEnd = FVector::Dist(Portals[Portals.Num() - 2].Location, EndPosition);
		for (int32 SegmentEndIndex = Portals.Num() - 2; SegmentEndIndex > 0; SegmentEndIndex--)
		{
			const FVector& SegmentEnd = Portals[SegmentEndIndex].Location;
			const FVector& SegmentStart = Portals[SegmentEndIndex - 1].Location;
			const FVector::FReal SegmentLength = FVector::Dist(SegmentStart, SegmentEnd);
			const FVector BackDirection = SegmentLength > UE_KINDA_SMALL_NUMBER ? (SegmentStart - SegmentEnd) / SegmentLength : FVector::ZeroVector;
			const FVector EndOffset = EndPosition - SegmentEnd;
			const FVector::FReal EndAlong = FVector::DotProduct(EndOffset, BackDirection);
			const FVector::FReal EndAcross = FMath::Sqrt(FMath::Max(0., EndOffset.SizeSquared() - FMath::Square(EndAlong)));
			if (EndAcross <= EndReachedDistance)
			{
				const FVector::FReal HalfWithinEndDistance = FMath::Sqrt(FMath::Square(EndReachedDistance) - FMath::Square(EndAcross));
				const FVector::FReal MinBack = FMath::Max(0., EndAlong - HalfWithinEndDistance);
				const FVector::FReal MaxBack = FMath::Min(SegmentLength, EndAlong + HalfWithinEndDistance);
				if (MinBack <= MaxBack)
				{
					const FVector::FReal Back = FMath::Clamp(EndAlong + EndAcross, MinBack, MaxBack);
					const FVector::FReal StraightDistance = FVector::Dist(SegmentEnd + Back * BackDirection, EndPosition);
					if (PathDistanceToSegmentEnd + Back > UE_SQRT_2 * StraightDistance + 1.)
					{
						return true;
					}
				}
			}
			PathDistanceToSegmentEnd += SegmentLength;
		}
		return false;
	}

	bool HasReachedEndOfPath(const FMassNavMeshShortPathFragment& ShortPath, const FVector& EntityLocation, const uint8 EndPointIndex)
	{
		// EndReachedDistance is expected to be a small value.
		// The goal is to trigger the path as done once we cross the finish line even if the entity is far from the path segment.
		// For big values this would mean backtracking on multiple segments. We don't want to waste time doing that, and we would be
		// limited by the size short path anyway, so we just do a rough check for big EndReachedDistance values.
		// Where the end can't tell by position alone, the agent's own progress must also have got far enough. Its progress only moves onto
		// segments it has reached, see UMassNavMeshPathFollowProcessor::Execute.
		// The agent must be across the last nav link of the short path, so that the end isn't reached from the link start when it is within
		// EndReachedDistance of it, e.g. at the end of a short final link, or past a thin wall a link crosses. Like at an update point, see
		// GetUpdatePointReach, it can stop a little short of the link end, within the block distance, but no further than the end of path
		// distance, nor than half the link, so that it isn't across a short link from its start.
		bool bAgentAcrossLastNavLink = true;
		if (ShortPath.LastNavLinkEndPointIndex > 0)
		{
			const float LinkEndDistance = ShortPath.Points[ShortPath.LastNavLinkEndPointIndex].Distance.Get();
			const float LinkLength = LinkEndDistance - ShortPath.Points[ShortPath.LastNavLinkEndPointIndex - 1].Distance.Get();
			// At least a unit, as path point distances are rounded to one.
			const float ShortOfLinkEnd = FMath::Max(1.f,
				FMath::Min3(FMassNavMeshShortPathFragment::UpdatePointBlockDistance, ShortPath.EndReachedDistance, 0.5f * LinkLength));
			bAgentAcrossLastNavLink = ShortPath.EntityProgressDistance >= LinkEndDistance - ShortOfLinkEnd;
		}
		// It must also be on the final segment where, after a nav link, an earlier part of the path comes within that distance of the end,
		// e.g. after one that turns back, so that it isn't reached on that earlier part, before the agent gets there. On a path without nav links,
		// being near the end is enough, as it was before nav links were followed, so that an agent held up just short of it, e.g. in a crowd at
		// a shared destination, still arrives. See FMassNavMeshShortPathFragment::bEndNearEarlierPath.
		const bool bAgentOnFinalSegment = ShortPath.EntityProgressDistance + 1.f >= ShortPath.Points[EndPointIndex-1].Distance.Get();
		const bool bAgentFarEnoughAlong = bAgentAcrossLastNavLink && (!ShortPath.bEndNearEarlierPath || bAgentOnFinalSegment);
		const float DistanceToEndSquared = (EntityLocation - ShortPath.Points[EndPointIndex].Position).SquaredLength();
		if (bAgentFarEnoughAlong && DistanceToEndSquared < FMath::Square(ShortPath.EndReachedDistance))
		{
			return true;
		}

		// Normal case: compute distance along final segment to detect if entity reached the end.
		// On a final segment shorter than EndReachedDistance, any projection onto it is past the finish line, e.g. from the end of a link or a
		// corner the agent hasn't got past, so there the agent must also be on the final segment itself, not only the move target.
		const float SegmentSize = ShortPath.Points[EndPointIndex].Distance.Get() - ShortPath.Points[EndPointIndex-1].Distance.Get();
		if (ShortPath.MoveTargetProgressDistance > ShortPath.Points[EndPointIndex-1].Distance.Get() && bAgentFarEnoughAlong
			&& (bAgentOnFinalSegment || SegmentSize > ShortPath.EndReachedDistance))
		{
			const FVector PreviousPointLocation = ShortPath.Points[EndPointIndex-1].Position;
			const FVector PathDir = (ShortPath.Points[EndPointIndex].Position - PreviousPointLocation).GetSafeNormal();

			const FVector RelativeLocation = EntityLocation - PreviousPointLocation;
			const float ProjectionOnSegment = RelativeLocation.Dot(PathDir);
			return ProjectionOnSegment > (SegmentSize - ShortPath.EndReachedDistance);
		}
		return false;
	}

	void SetNavLinkArea(FMassNavMeshPathSection& Section, const ANavigationData* NavData)
	{
		const FNavMeshNodeFlags LinkStartFlags(Section.LinkStart.Flags);
		Section.LinkAreaID = LinkStartFlags.Area;
		Section.LinkAreaFlags = LinkStartFlags.AreaFlags;
		Section.LinkAreaClass = NavData ? NavData->GetAreaClass(LinkStartFlags.Area) : nullptr;
	}

	void AppendSectionPortals(FNavCorridor& PathCorridor, TConstArrayView<FNavCorridorPortal> SectionPortals, FMassNavMeshPathSection& Section,
		const bool bStartsAtPreviousSectionEnd)
	{
		if (SectionPortals.IsEmpty())
		{
			Section.StartPortalIndex = PathCorridor.Portals.Num();
			Section.EndPortalIndex = PathCorridor.Portals.Num() - 1;
			return;
		}

		// A walk section's corridor can move the location at its ends away from the path point, e.g. onto its portal there when the navmesh
		// clips it, while a nav link section's portals stay at the link ends, which the agent must reach. Moving either would lose the
		// navmesh clipping or the link end, so where they are apart, both portals are kept, like at a sharp turn.
		const FNavCorridorPortal& FirstPortal = SectionPortals[0];
		const bool bMeetsPreviousSection = bStartsAtPreviousSectionEnd && !PathCorridor.Portals.IsEmpty()
			&& Private::IsSameLocation(PathCorridor.Portals.Last().Location, FirstPortal.Location);

		// Where the path turns sharply at the boundary, one portal can't follow both sections: kept facing either one, its sides reach into the
		// other's lane and the edges joining them come close to or cross the path, and turned in between, they can leave the walk section's
		// navmesh clipping.
		// So both portals are kept, and the short path marks no corridor between them, see FMassNavMeshPathPoint::bNoBoundaryToNext.
		bool bSharesBoundaryPortal = bMeetsPreviousSection
			&& CanShareBoundaryPortal(PathCorridor.Portals.Last().Left, PathCorridor.Portals.Last().Right, FirstPortal.Left, FirstPortal.Right);

		// The walk portals at both ends of a short link can each be close enough to the link's to be shared, but turned enough apart that
		// the sides of the second end up behind those of the first, so the same applies.
		if (bSharesBoundaryPortal)
		{
			if (Section.bIsNavLink)
			{
				bSharesBoundaryPortal = SectionPortals.Num() < 2 || AreSidesInPathOrder(PathCorridor.Portals.Last(), SectionPortals[1]);
			}
			else
			{
				bSharesBoundaryPortal = PathCorridor.Portals.Num() < 2
					|| AreSidesInPathOrder(PathCorridor.Portals[PathCorridor.Portals.Num() - 2], FirstPortal);
			}
		}

		if (bSharesBoundaryPortal)
		{
			// A link's portals are as wide as the corridor, while a walk section's are clipped to the navmesh, so keep the walk section's portal.
			if (!Section.bIsNavLink)
			{
				PathCorridor.Portals.Last() = FirstPortal;
			}
			Section.StartPortalIndex = PathCorridor.Portals.Num() - 1;
		}
		else
		{
			Section.StartPortalIndex = PathCorridor.Portals.Num();
			PathCorridor.Portals.Add(FirstPortal);
		}
		PathCorridor.Portals.Append(SectionPortals.RightChop(1));
		Section.EndPortalIndex = PathCorridor.Portals.Num() - 1;
	}
}
