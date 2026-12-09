// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"
#include "MassCommonTypes.h"
#include "MassNavigationTypes.h"
#include "AI/Navigation/NavigationTypes.h"
#include "Containers/ArrayView.h"
#include "Containers/StaticArray.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "MassNavMeshNavigationFragments.generated.h"

#define UE_API MASSNAVMESHNAVIGATION_API

struct FMassNavMeshPathSection;
struct FNavCorridor;

/** Navmesh path point data */
USTRUCT()
struct FMassNavMeshPathPoint
{
	GENERATED_BODY()

	/** Portal left limit. */
	FVector Left = FVector::ZeroVector;
	
	/** Portal right limit. */
	FVector Right = FVector::ZeroVector;

	/** Position of the path. */
	FVector Position = FVector::ZeroVector;

	/** Tangent direction of the path. */
	FMassSnorm8Vector2D Tangent;

	/** Distance along the path from first point. */
	FMassInt16Real Distance = FMassInt16Real(0.f);

	/**
	 * True when the corridor from this point to the next has no sides for boundary avoidance: along a nav link, whose lane has no navmesh
	 * to bound it, or between the two portals of a section boundary that were both kept, see UE::MassNavigation::AppendSectionPortals.
	 */
	uint8 bNoBoundaryToNext : 1 = false;

	/** True when the path from this point to the next is along a nav link, which also sets bNoBoundaryToNext. */
	uint8 bNavLinkToNext : 1 = false;
};

/** Short path used for navmesh navigation */
USTRUCT()
struct FMassNavMeshShortPathFragment : public FMassFragment
{
	GENERATED_BODY()

	// The deprecated member below would otherwise warn in these.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FMassNavMeshShortPathFragment() = default;
	FMassNavMeshShortPathFragment(const FMassNavMeshShortPathFragment&) = default;
	FMassNavMeshShortPathFragment(FMassNavMeshShortPathFragment&&) = default;
	FMassNavMeshShortPathFragment& operator=(const FMassNavMeshShortPathFragment&) = default;
	FMassNavMeshShortPathFragment& operator=(FMassNavMeshShortPathFragment&&) = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/* Maximum number of points on the short path */
	static constexpr uint8 MaxPoints = 8;

	/* Number of points beyond the update point */
	static constexpr uint8 NumPointsBeyondUpdate = 3;

	void Reset()
	{
		MoveTargetProgressDistance = 0.f;
		EntityProgressDistance = 0.f;
		EndReachedDistance = 20.f;
		NumPoints = 0;
		EntityReachedSegmentIndex = 0;
		UpdatePointIndex = 0;
		LastNavLinkEndPointIndex = 0;
		UpdatePointReachRadius = 0.f;
		UpdatePointReachHeight = UE_BIG_NUMBER;
		UpdatePointBlockTimeout = 0.f;
		UpdatePointClosestDistance = FLT_MAX;
		UpdatePointClosestDirectDistance = FLT_MAX;
		UpdatePointNoProgressTime = 0.f;
		bPartialResult = false;
		bDone = false;
		bAgentMustReachUpdatePoint = false;
		bBlocked = false;
		bPathHasNavLink = false;
		bEndNearEarlierPath = false;
		bInitialized = false;
	}

	/** Returns true if we are done progressing on the short path. */
	bool IsDone() const
	{
		return NumPoints == 0 || bDone;
	}

	/**
	 * Fill Points from Corridor.
	 * @param InUpdatePortalIndex Optional corridor portal that should be the update point of the short path, when it is close enough
	 *		to be reached by this short path. Used to get notified exactly when the agent reaches that portal.
	 * @param InUpdatePointReachRadius When the update point is InUpdatePortalIndex, the short path is only done once the agent itself is within
	 *		this 2D distance of it, or past it, not as soon as the move target gets there.
	 * @param InUpdatePointReachHeight When the update point is InUpdatePortalIndex, the agent must also be within this height of it.
	 * @param InSections Sections of the path InCorridor was built from, to tell where it has no sides, see bNoBoundaryToNext.
	 */
	UE_API bool RequestShortPath(const TSharedPtr<FNavCorridor>& InCorridor, const int32 InNavCorridorStartIndex, const uint8 InNumLeadingPoints,
		const float InEndReachedDistance,
		const int32 InUpdatePortalIndex = INDEX_NONE, const float InUpdatePointReachRadius = 0.f,
		const float InUpdatePointReachHeight = UE_BIG_NUMBER, TConstArrayView<FMassNavMeshPathSection> InSections = {});

	/** Portal points */
	TStaticArray<FMassNavMeshPathPoint, MaxPoints> Points;
	
	/** Current progress distance along the short path. */
	float MoveTargetProgressDistance = 0.f;

	/** Distance along the short path the agent itself had progressed to when last updated. RequestShortPath starts it at zero. */
	float EntityProgressDistance = 0.f;

	/** Distance from the end of path used to confirm that the destination is reached. */
	float EndReachedDistance = 20.f;
	
	/** Number of points on path. */
	uint8 NumPoints = 0;

	UE_DEPRECATED(6.0, "Nothing reads it. The intent at the end of the path is FMassNavMeshCachedPathFragment::EndOfPathIntent.")
	EMassMovementAction EndOfPathIntent = EMassMovementAction::Stand;

	/**
	 * Incremented when the points change, by RequestShortPath or UE::MassNavigation::ActivateActionStand, so that users of them can tell.
	 * Not cleared by Reset.
	 */
	uint8 RequestSerial = 0;

	/** Index of the last segment, by its start point, that the agent itself has reached. Its progress is only looked for up to there. */
	uint8 EntityReachedSegmentIndex = 0;

	/** Point where a partial short path is done and the next one is requested. Last point when the short path is not partial. */
	uint8 UpdatePointIndex = 0;

	/**
	 * Last point that is the end of a nav link starting on the short path, i.e. at the point before it, zero when there is none. The end of the
	 * path only counts once the agent is across that link, see UE::MassNavigation::HasReachedEndOfPath.
	 */
	uint8 LastNavLinkEndPointIndex = 0;

	/** When bAgentMustReachUpdatePoint is set, 2D distance from the update point at which the agent has reached it. */
	float UpdatePointReachRadius = 0.f;

	/**
	 * When bAgentMustReachUpdatePoint is set, height difference from the update point within which the agent has reached it. Height
	 * smoothing only approaches the move target's height, so it should be at least UpdatePointBlockDistance, which the agent can stop short
	 * of without counting as making progress.
	 */
	float UpdatePointReachHeight = UE_BIG_NUMBER;

	/**
	 * When bAgentMustReachUpdatePoint is set, time the agent may go without getting UpdatePointBlockDistance closer to the update point,
	 * while the move target waits for it there or is held back before it, until it counts as blocked, like UPathFollowingComponent's block
	 * detection. Zero waits indefinitely.
	 */
	float UpdatePointBlockTimeout = 0.f;

	/** Least distance the agent had left to the update point, along the path plus its distance from the path, as of when it last made progress. */
	float UpdatePointClosestDistance = FLT_MAX;

	/** Least straight distance the agent had to the update point as of when it last made progress. */
	float UpdatePointClosestDirectDistance = FLT_MAX;

	/** Time spent waiting for the agent to reach the update point since it last made progress. */
	float UpdatePointNoProgressTime = 0.f;

	/** Distance the agent has to get closer to the update point by to count as making progress. Same as UPathFollowingComponent's default. */
	static constexpr float UpdatePointBlockDistance = 10.f;

	/** True if the path was partial. */
	uint8 bPartialResult : 1 = false;

	/** True when path follow is completed. */
	uint8 bDone : 1 = false;

	/** True when the short path is only done once the agent itself reaches the update point, see UpdatePointReachRadius. */
	uint8 bAgentMustReachUpdatePoint : 1 = false;

	/** True when the short path is done because the agent was blocked before reaching the update point, see UpdatePointBlockTimeout. */
	uint8 bBlocked : 1 = false;

	/**
	 * True when the path the short path was requested along has a nav link, even one that no longer is on the short path. Only set on the
	 * short path that ends the path, i.e. one that isn't partial.
	 */
	uint8 bPathHasNavLink : 1 = false;

	/**
	 * True when the short path ends the path, which has a nav link, and a part of the path before the final segment comes back near the
	 * end, see UE::MassNavigation::IsPathEndNearEarlierPart. Found over the whole path, as that part can be before the start of the short
	 * path, which can be past where the agent is.
	 */
	uint8 bEndNearEarlierPath : 1 = false;

	/** True when the path has been initialized. */
	uint8 bInitialized : 1 = false;
};

enum class EMassNavigationPathSource : uint8
{
	NavMesh,
	Spline,
	Unset
};

/**
 * Part of a navmesh path, either walked on the navmesh or crossing a nav link.
 * The corridor of a path is built per section, because there is no navmesh under a link to find corridor boundaries on.
 */
struct FMassNavMeshPathSection
{
	/** Index of the first portal of the section in the path corridor. Shared with the last portal of the previous section. */
	int32 StartPortalIndex = 0;

	/** Index of the last portal of the section in the path corridor (inclusive). */
	int32 EndPortalIndex = 0;

	/**
	 * Index of the first path point of the section in the navigation path when the sections were built. The navigation system can update
	 * a path in place when the navmesh under it changes, after which the index no longer names that point, see LinkStart.
	 */
	int32 StartPathPointIndex = 0;

	/** Index of the last path point of the section in the navigation path (inclusive) when the sections were built, see StartPathPointIndex. */
	int32 EndPathPointIndex = 0;

	/** For a nav link section, the path points of the link start and end, kept here as the navigation path can be updated in place. */
	FNavPathPoint LinkStart;
	FNavPathPoint LinkEnd;

	/** Id of the custom nav link crossed by this section. Invalid for walking sections and for simple nav links. */
	FNavLinkId CustomNavLinkId;

	/**
	 * The nav area of the link, which tells how it is to be crossed, set by UE::MassNavigation::SetNavLinkArea. Every kind of nav link has
	 * one, unlike CustomNavLinkId. LinkAreaClass, LinkAreaID and LinkAreaFlags only mean something for a nav link section: a walk section
	 * keeps their defaults, and an area ID of 0 is also a real one.
	 * The class is null when the navigation data has no class for LinkAreaID, or once that class is unloaded.
	 */
	TWeakObjectPtr<const UClass> LinkAreaClass;

	/** The link's area ID on the navigation data the path was found on, see LinkAreaClass and FNavMeshNodeFlags::Area. */
	uint8 LinkAreaID = 0;

	/** The flags of the link's area, see LinkAreaClass, FNavMeshNodeFlags::AreaFlags and UNavArea::GetAreaFlags. */
	uint16 LinkAreaFlags = 0;

	/** True if this section crosses a nav link. */
	bool bIsNavLink = false;
};

/** Custom nav link that accepted a custom move through OnLinkMoveStarted, and the agent it was given. Only used on the game thread. */
struct FMassNavMeshCustomNavLinkUse
{
	TWeakObjectPtr<UObject> CustomNavLink;
	TWeakObjectPtr<UObject> Agent;
};

/**
 * Whether a custom nav link with its own reach condition, which replaces the usual one for UPathFollowingComponent, takes the agent as
 * having reached its start. The path follow task sets it up when it asks, and the command that asks the link on the game thread sets
 * Result, which the task reads once that command has run.
 */
struct FMassNavMeshCustomNavLinkReachCheck
{
	enum class EResult : uint8
	{
		/** The link hasn't answered yet. */
		Pending,
		/** The link has no reach condition of its own, or the entity had no actor to ask it with, so the usual one applies. */
		NoCustomCondition,
		Reached,
		NotReached
	};

	/** Corridor portal of the link start asked about. */
	int32 LinkStartPortalIndex = INDEX_NONE;

	/** World time the agent last got UpdatePointBlockDistance closer to the link start while refused, for NavLinkBlockTimeout. */
	double LastProgressTime = 0.;

	/** Least distance the agent had to the link start as of LastProgressTime. */
	FVector::FReal ClosestDistance = UE_BIG_NUMBER;

	/**
	 * Whether the link was last asked once the agent was on the segment into the link start. Like UPathFollowingComponent, which asks
	 * for its current move segment only, only such an answer counts; before that, the link is only asked again and again on the way.
	 */
	bool bAskedFromSegmentIntoLink = false;

	/**
	 * The entity's actor the link answered for, null when it wasn't asked, e.g. the entity had no actor. Mass can change an entity's actor,
	 * so should the entity have another one by the time it starts using the link, the link is asked again then, see
	 * FMassNavMeshPathFollowTask::StartUsingCustomNavLink.
	 */
	TWeakObjectPtr<const UObject> Agent;

	/** Name of the link asked, for logging. */
	FName CustomNavLinkName;

	EResult Result = EResult::Pending;
};

/** Current navmesh path */
USTRUCT()
struct FMassNavMeshCachedPathFragment : public FMassFragment
{
	GENERATED_BODY()

	/** Reference to a FNavigationPath. */
	FNavPathSharedPtr NavPath;

	/** Sections of NavPath, in path order. */
	TArray<FMassNavMeshPathSection> Sections;

	/** Reference to an FNavCorridor. Built out of a navigation path, joining the corridors of its sections. */
	TSharedPtr<FNavCorridor> Corridor;

	/** Index of the section the agent last reached in Sections, INDEX_NONE before the first one. */
	int32 CurrentSectionIndex = INDEX_NONE;

	/** Movement intent at the end of the path. Intermediate short paths end with Move so that agents keep their speed between them. */
	EMassMovementAction EndOfPathIntent = EMassMovementAction::Stand;

	/** Index used to keep track of progression on the navmesh path. */
	uint16 NavPathNextStartIndex = 0;
	/** Source of the path, navmesh or else. */
	EMassNavigationPathSource PathSource = EMassNavigationPathSource::Unset;

	/**
	 * Custom nav link the agent started using, until it is sent OnLinkMoveFinished. Like UPathFollowingComponent, the link is finished
	 * when the agent is past it, when the next custom link starts or when following the path ends. Set and cleared by the path follow
	 * task, possibly on a worker thread, when it queues the commands that notify the link on the game thread. A start and its finish share
	 * it, so the finish neither depends on the entity, which game code run by a link can destroy, nor sees the link of another start.
	 */
	TSharedPtr<FMassNavMeshCustomNavLinkUse> CustomNavLinkUse;

	/** Check of the custom reach condition of the custom nav link starting where the current short path ended, while one is under way. */
	TSharedPtr<FMassNavMeshCustomNavLinkReachCheck> CustomNavLinkReachCheck;

	/** Number of points before the starting point. */
	static constexpr uint8 NumLeadingPoints = 1;
};

template<>
struct TMassFragmentTraits<FMassNavMeshCachedPathFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

USTRUCT()
struct FMassNavMeshBoundaryFragment : public FMassFragment
{
	GENERATED_BODY()

	/** MovementTarget position when UMassNavMeshNavigationBoundaryProcessor was last updated. Used to identify when a new update is needed. */
	FVector LastUpdatePosition = FVector::ZeroVector;

	/** FMassNavMeshShortPathFragment::RequestSerial of the short path the edges were last made from. */
	uint8 LastShortPathRequestSerial = 0;

	/** Height of the path where the agent had got to when the edges were last made, which only cover the floor it was on. */
	FVector::FReal LastUpdateAgentZ = 0.;

	/** FMassNavMeshShortPathFragment::EntityReachedSegmentIndex when the edges were last made, which start from the agent's segment. */
	uint8 LastUpdateReachedSegmentIndex = 0;
};

#undef UE_API
