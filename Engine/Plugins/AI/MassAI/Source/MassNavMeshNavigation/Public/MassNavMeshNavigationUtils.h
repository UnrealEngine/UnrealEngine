// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "EngineDefines.h"
#include "Math/Vector.h"

class ANavigationData;
class UObject;
struct FMassEntityHandle;
struct FMassEntityView;
struct FMassMoveTargetFragment;
struct FMassNavMeshPathSection;
struct FMassNavMeshShortPathFragment;
struct FMassTransformHeightAboveFeetFragment;
struct FNavCorridor;
struct FNavCorridorPortal;

namespace UE::MassNavigation
{
	MASSNAVMESHNAVIGATION_API bool ActivateActionStand(
		const UObject* Requester, const FMassEntityHandle Entity, const float DesiredSpeed, FMassMoveTargetFragment& InOutMoveTarget, FMassNavMeshShortPathFragment& OutShortPath);

	MASSNAVMESHNAVIGATION_API bool ActivateActionAnimate(
		const UObject* Requester, const FMassEntityHandle Entity, FMassMoveTargetFragment& MoveTarget);

	/**
	 * Height of the entity's transform above the agent's feet, which is where Mass navigation keeps it: the capsule's half height while
	 * capsule sync alone copies the capsule's center to the transform, see FMassTransformHeightAboveFeetFragment, and otherwise 0.
	 * @param HeightAboveFeet The entity's fragment, null when it has none, which leaves the transform at the feet.
	 */
	MASSNAVMESHNAVIGATION_API float GetTransformHeightAboveFeet(const FMassTransformHeightAboveFeetFragment* HeightAboveFeet);

	/** The agent's feet from its transform's TransformLocation, see GetTransformHeightAboveFeet. */
	MASSNAVMESHNAVIGATION_API FVector GetAgentFeetLocation(const FMassEntityView& EntityView, const FVector& TransformLocation);

	/**
	 * The agent's feet from its transform's TransformLocation and the entity's fragment, e.g. one a StateTree task declares as external data.
	 * @param HeightAboveFeet The entity's fragment, null when it has none, which leaves the transform at the feet.
	 */
	MASSNAVMESHNAVIGATION_API FVector GetAgentFeetLocation(const FMassTransformHeightAboveFeetFragment* HeightAboveFeet,
		const FVector& TransformLocation);

	/**
	 * Whether the agent has passed a point of the short path before its update point, as UMassNavMeshPathFollowProcessor tests it: crossed
	 * the gate there, the line through the point halfway between the segments into and out of it. The gate reaches across as far as the
	 * portal there, plus a little, and on the inside of the turn, as steering cuts it, as far as the segment out of the point is long, or
	 * for an agent still nearer the segment into a turn sharper than a right angle, as far as the move target got past the point plus the
	 * end of path distance. Anywhere past the gate counts, e.g. after being pushed around the outside of the turn, but for that agent, not
	 * the first half of the segment into the point, which the gate runs back close to. Where there is no
	 * turn in 2D to halve, e.g. at either end of a vertical link, or where the path turns right back, the agent passes the point at or past
	 * the portal there, or past the end of the segment into it. At the end of a vertical link, the agent also has to be near its height.
	 * @param EntityLocation The agent's location at its feet, see GetUpdatePointReach.
	 * @param MoveTargetPastPointDistance How far along the path the move target is past the point, negative when short of it.
	 */
	MASSNAVMESHNAVIGATION_API bool HasAgentPassedPoint(const FMassNavMeshShortPathFragment& ShortPath, const uint8 PointIndex,
		const FVector& EntityLocation, const float MoveTargetPastPointDistance);

	/**
	 * Start of the last segment into a point of the short path that is more than a unit long on a horizontal axis. Points can be within that
	 * of it, e.g. where a section boundary keeps both of its portals, so this is the point before those, or the first point of the short path
	 * when all are.
	 * @param PointIndex A point after the first one.
	 */
	MASSNAVMESHNAVIGATION_API int32 GetLastSegmentStartIndex(const FMassNavMeshShortPathFragment& ShortPath, const uint8 PointIndex);

	/**
	 * Start of the first segment of the way into a point of the short path, on which the agent is coming to it: the last segment into it, see
	 * GetLastSegmentStartIndex, or the one before that, where the last one only joins two portals kept apart at a section boundary.
	 * @param PointIndex A point after the first one.
	 */
	MASSNAVMESHNAVIGATION_API int32 GetWayInSegmentStartIndex(const FMassNavMeshShortPathFragment& ShortPath, const uint8 PointIndex);

	/** Where an agent stands with regard to the update point of its short path, see GetUpdatePointReach. */
	struct FMassNavMeshUpdatePointReach
	{
		/** True when the agent itself has reached the update point, or doesn't need to, see bAgentMustReachUpdatePoint of the short path. */
		bool bReached = false;

		/** 2D direction of the last segment into the update point that has a horizontal length, zero when there is none. */
		FVector LastSegmentDirection2D = FVector::ZeroVector;

		/** Height of a vertical link into the update point, zero when there is none. */
		FVector::FReal VerticalLinkHeight = 0.;

		/** True when the agent is at or past the update point in 2D, whether or not at its height. */
		bool bAgentAtUpdatePoint2D = false;
	};

	/**
	 * Whether the agent itself has reached the update point of a short path whose move target got there, as UMassNavMeshPathFollowProcessor
	 * tests it.
	 * @param EntityLocation The agent's location at its feet, like the path, whatever point of the agent the transform is at, see
	 *		GetTransformHeightAboveFeet. Heights are compared against it.
	 * @param ClosestSegmentIndex Segment of the short path the agent is on.
	 * @param ClosestDistanceSquare Squared distance of the agent to that segment.
	 */
	MASSNAVMESHNAVIGATION_API FMassNavMeshUpdatePointReach GetUpdatePointReach(const FMassNavMeshShortPathFragment& ShortPath,
		const FVector& EntityLocation, const uint8 UpdatePointIndex, const uint8 ClosestSegmentIndex, const float ClosestDistanceSquare);

	/**
	 * Whether the agent has reached the end of a short path that isn't partial, at EndPointIndex, as UMassNavMeshPathFollowProcessor tests it.
	 * @param EntityLocation The agent's location at its feet, see GetUpdatePointReach.
	 */
	MASSNAVMESHNAVIGATION_API bool HasReachedEndOfPath(const FMassNavMeshShortPathFragment& ShortPath, const FVector& EntityLocation,
		const uint8 EndPointIndex);

	/**
	 * Whether a part of a path before its final segment, through the locations of Portals, comes back within EndReachedDistance of its end:
	 * further from it along the path than UE_SQRT_2 times the straight line, which a turn of up to a right angle can't make. The end of such
	 * a path isn't reached from that earlier part, see HasReachedEndOfPath.
	 */
	MASSNAVMESHNAVIGATION_API bool IsPathEndNearEarlierPart(TConstArrayView<FNavCorridorPortal> Portals, const float EndReachedDistance);

	/** Whether two portals at the same location face alike enough to be merged into one: their sides differ by less than 60 degrees. */
	MASSNAVMESHNAVIGATION_API bool CanShareBoundaryPortal(const FVector& LeftA, const FVector& RightA, const FVector& LeftB, const FVector& RightB);

	/**
	 * Appends the portals of a path section's corridor to the corridor of the whole path and records the section's portal range in it.
	 * A section starting where the previous one ends shares its boundary portal with it, so that short paths flow from one section to the next,
	 * unless the path turns sharply there (see CanShareBoundaryPortal), sharing would fold the corridor over across a nav link, or the
	 * walk section's corridor moved its end away from the path point, in which case both are kept, with no corridor between them (see
	 * FMassNavMeshPathPoint::bNoBoundaryToNext). The shared portal is the walk section's, as it is clipped to the navmesh while a nav
	 * link section's portals span the whole corridor width.
	 * @param bStartsAtPreviousSectionEnd True when the section starts at the path point the previous section ends at.
	 */
	MASSNAVMESHNAVIGATION_API void AppendSectionPortals(FNavCorridor& PathCorridor,
		TConstArrayView<FNavCorridorPortal> SectionPortals, FMassNavMeshPathSection& Section, const bool bStartsAtPreviousSectionEnd);

	/**
	 * Records the nav area of a nav link section, see FMassNavMeshPathSection::LinkAreaClass, from its LinkStart, whose flags hold the area of
	 * the polygon after it, the link's own, see FNavMeshNodeFlags.
	 * @param NavData The navigation data the path was found on, for the area's class. Null leaves the class null, e.g. in tests.
	 */
	MASSNAVMESHNAVIGATION_API void SetNavLinkArea(FMassNavMeshPathSection& Section, const ANavigationData* NavData);
};
