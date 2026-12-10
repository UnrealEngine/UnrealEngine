// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "NavDrivablePathPlanner.h"
#include "NavDrivablePathTypes.h"
#include "NavigationTestingActor.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "NavDrivablePathTestingActor.generated.h"

class UNavDrivablePathTestRenderingComponent;
struct FPathFindingQuery;

/**
 * Pairs two of these on a navmesh to plan an arc path between them: the actor with bSearchStart asks for an FArcNavMeshPath with
 * its PlanParams and the actors' forward vectors, and SearchPathTo plans it after the engine's search, along the route the base's
 * OffsetFromCornersDistance produced. A plain ANavigationTestingActor as the search start plans nothing. The base's
 * bUseRaycastStraightening changes nothing here: FArcNavMeshPath always asks for raycast straightening.
 */
UCLASS(MinimalAPI)
class ANavDrivablePathTestingActor : public ANavigationTestingActor
{
	GENERATED_BODY()

public:
	ANavDrivablePathTestingActor(const FObjectInitializer& ObjectInitializer);

	virtual FPathFindingQuery BuildPathFindingQuery(const ANavigationTestingActor* Goal) const override;
	virtual void SearchPathTo(ANavigationTestingActor* Goal) override;
	/** Runs the base's handling, then SyncPlanStateWithLastPath, so a repath the navigation system ran is planned at once. */
	virtual void OnPathEvent(FNavigationPath* InvalidatedPath, ENavPathEvent::Type Event) override;
	/** Runs the base's clear, then SyncPlanStateWithLastPath, so the plan state and the drawing drop the path with it. */
	virtual void ClearLastPath() override;

	/** Every registration pass registers the base actor's render component again, so bDrawEnginePath is applied here. */
	virtual void PostRegisterAllComponents() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR

	/** What the last plan passed through; filled by SearchPathTo. */
	const UE::NavDrivablePath::FPlanDebugGeometry& GetPlanDebugGeometry() const
	{
		return PlanDebugGeometry;
	}

	/** Box of the navmesh polygons the drawing outlines whole: the last plan's corridor, its free space and its rejected corridors. */
	const FBox& GetPlanPolygonBounds() const
	{
		return PlanPolygonBounds;
	}

	/** Returns the points of LastPath as the engine's search returned them, before PlanArcPath replaced them; empty without a path. */
	TConstArrayView<FNavPathPoint> GetNavMeshPathPoints() const
	{
		return NavMeshPathPoints;
	}

	/** Parameters of the plans this actor requests through FArcNavMeshPath. */
	UPROPERTY(EditAnywhere, Category = "Drivable Path")
	FNavDrivablePathPlanParams PlanParams;

	/** The goal heading is the goal actor's forward vector; when false, the direction of the last string-pulled segment. */
	UPROPERTY(EditAnywhere, Category = "Drivable Path")
	bool bUseGoalActorForwardVector = true;

	/**
	 * Names the stage PlanStats.Stage must report when the scenario automation test runs this pair, read on the search-start actor;
	 * None means no arc path is expected.
	 */
	UPROPERTY(EditAnywhere, Category = "Drivable Path")
	ENavDrivablePathPlanStage ExpectedPlanStage = ENavDrivablePathPlanStage::None;

	/** Stats of the last plan, whether or not it produced an arc path; a duplicate starts without, as it starts without a path. */
	UPROPERTY(Transient, DuplicateTransient, VisibleAnywhere, Category = "Drivable Path Status")
	FNavDrivablePathPlanStats PlanStats;

	/** Set when the path's points follow the arcs of the last plan; a duplicate starts without, as it starts without a path. */
	UPROPERTY(Transient, DuplicateTransient, VisibleAnywhere, Category = "Drivable Path Status")
	bool bHasArcPath = false;

	/**
	 * Fill PlanDebugGeometry during the plan. Off, the route, stations, junctions, walls and rejected corridors are not drawn,
	 * and PlanStats.PlanTimeMicroseconds excludes the copies that record them.
	 */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bRecordPlanDebugGeometry = true;

	/**
	 * Registers ANavigationTestingActor's own render component, which draws everything the base's Debug options ask for: LastPath's
	 * points (the arc path once planned) with their labels, the querying extent box, the A* node pool and its step diff, the distance to
	 * the closest wall and the raycast to the query target. Off, those options draw nothing on this actor.
	 */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawEnginePath = false;

	/** Draws the string-pulled path the engine's search returned as a dashed line; the arc path was planned along it. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawNavMeshPath = true;

	/** Path segments in FArcNavMeshPath::GetPrimitiveDebugColor's colors, white for a straight. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawArcPath = true;

	/** An arrow from each end of the path along the direction the plan was asked for there, both in yellow. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawStartAndGoalDirections = true;

	/** Outlines of the corridor polygons the arc path was planned along. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawCorridor = true;

	/** Outlines of every free-space polygon of the last attempt, and its walls in dark green. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawFreeSpace = true;

	/** Walls of the band the last attempt built (bBandFirstAttempt) in purple; nothing when no band was built. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawBand = true;

	/** The route the stations were placed along and each station as its cross-section segment. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawStations = false;

	/** Every junction the lattice sampled, as a short arrow along its heading. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawJunctions = false;

	/** Outlines of the corridors of the attempts that failed, in red. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawRejectedCorridors = true;

	/** Draws a card beside the actor with the last plan's result, stage, tightest arc radius, length and time. */
	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawPlanCard = true;

private:
	/**
	 * Follows LastPath: a search or a clear replaces it, and a repath the navigation system runs in place leaves its arc plan pending;
	 * the plan state is dropped or planned to match, else left alone. Runs after a search, after a clear and from the path's repath events.
	 */
	void SyncPlanStateWithLastPath();
	/** Plans LastPath's arcs and refreshes the plan state and the drawing from it; clears them when there is no path. */
	void PlanLastPath();
	/** Rebuilds this actor's drawing and the base's. */
	void MarkDrawingDirty();
	/** Registers or unregisters the base actor's render component to match bDrawEnginePath. */
	void ApplyEnginePathDrawing();

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<UNavDrivablePathTestRenderingComponent> RenderingComponent;
#endif // WITH_EDITORONLY_DATA

	UE::NavDrivablePath::FPlanDebugGeometry PlanDebugGeometry;
	/** A snapshot taken with the plan on the game thread, so the render bounds read no navmesh while a frame's deferred updates run in parallel. */
	FBox PlanPolygonBounds = FBox(ForceInit);
	/** Copied from LastPath by SearchPathTo before the plan; cleared with the plan state. */
	TArray<FNavPathPoint> NavMeshPathPoints;
	/** The goal SearchPathTo was last given, whose heading a plan after a repath takes; the base's OtherActor can name another actor. */
	TWeakObjectPtr<const ANavigationTestingActor> LastSearchGoal;
	/** Tracks the path the plan state and the drawing describe; a different LastPath means both are stale. */
	TWeakPtr<FNavigationPath, ESPMode::ThreadSafe> LastSeenPath;
	/** Whether LastSeenPath was set from no path; the weak pointer alone reads the same once a dropped path is gone. */
	bool bLastSeenPathWasNull = true;
	/** Whether LastSeenPath was a valid arc path when the plan state was last refreshed; a repath can turn it invalid in place. */
	bool bLastSeenPathWasValid = false;
};
