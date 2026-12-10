// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathPlanner.h"
#include "NavDrivablePathTypes.h"
#include "NavigationData.h"
#include "NavMesh/NavMeshPath.h"
#include "Templates/SharedPointer.h"

#define UE_API NAVDRIVABLEPATH_API

class ANavigationData;
class UCanvas;
class UNavigationSystemV1;
struct FLogCategoryBase;
struct FPathFindingQuery;
struct FVisualLogEntry;

namespace UE::NavDrivablePath
{
	struct FArcNavMeshPath;
	using FArcNavMeshPathSharedPtr = TSharedPtr<FArcNavMeshPath, ESPMode::ThreadSafe>;

	/** Converts FNavDrivablePathPlanStats::PlanTimeMicroseconds to milliseconds when divided by. */
	constexpr double MicrosecondsPerMillisecond = 1000.;

	/**
	 * Replaces a string-pulled navmesh path's points with arcs and straights of the plan parameters' turning radius, each point lifted
	 * onto its polygon. The engine fills the path through Query.PathInstanceToFill and never plans it: the owner calls PlanArcPath after
	 * each fill, and a failed plan keeps the string-pulled points. A planned path's corridor carries no costs, so GetCostFromIndex is 0.
	 */
	struct FArcNavMeshPath : public FNavMeshPath
	{
		using Super = FNavMeshPath;
		static UE_API const FNavPathType Type;

		UE_API FArcNavMeshPath();

		/**
		 * Creates the path through InOutQuery.NavData and sets it as the query's PathInstanceToFill; null when the query has
		 * no navigation data. InGoalDirection unset means the direction of the last string-pulled segment at plan time. The path copies the
		 * query's filter and cost limit now and plans with the copy, as a repath searches with it; a caller that changes them on the query
		 * before its search calls SetQueryData with the query, so the plan and the repath use what the search used.
		 */
		static UE_API FArcNavMeshPathSharedPtr CreateForQuery(FPathFindingQuery& InOutQuery
			, const FNavDrivablePathPlanParams& InPlanParams
			, const FVector& InStartDirection
			, const TOptional<FVector>& InGoalDirection);

		/**
		 * Finds the path with the navigation system's synchronous search and plans the arcs on it: CreateForQuery, FindPathSync, then
		 * PlanArcPath when the search succeeded. The result's Path is the arc path, string-pulled while HasArcPath() is false. Error with no
		 * path when NavigationSystem is null or the query has no navigation data. Game thread only.
		 */
		static UE_API FPathFindingResult FindArcPathSync(UNavigationSystemV1* NavigationSystem
			, FPathFindingQuery Query
			, const FNavDrivablePathPlanParams& InPlanParams
			, const FVector& InStartDirection
			, const TOptional<FVector>& InGoalDirection
			, FPlanDebugGeometry* OutDebugGeometry = nullptr
			, EPathFindingMode::Type Mode = EPathFindingMode::Regular);

		/**
		 * Plans the arcs along the string-pulled points and replaces PathPoints with the tessellation; the end points keep their flags and
		 * locations, and the corridor becomes the polygons the points pass through. Fails, leaving the points, when the path is not valid,
		 * crosses a nav link, has a TessellationTolerance under MinTessellationToleranceUU, or no arc path fits; a planned path returns
		 * true without planning again while it is valid. Game thread only, else false with a warning. OutDebugGeometry is filled only when
		 * the plan runs. The segments between the lifted points are straight, as a string-pulled path's are, so they do not follow a detail
		 * mesh that slopes inside a polygon.
		 * The path's observers get no event for the replaced points: a repath's update event fires before the owner can plan, so an owner
		 * whose follower cached the string-pulled points has to update it after the plan. Many consecutive points can share one polygon, so
		 * a follower that finds its segment by the polygons of its two points (UPathFollowingComponent::DetermineStartingPathPoint) picks
		 * the first of them.
		 */
		UE_API bool PlanArcPath(FPlanDebugGeometry* OutDebugGeometry = nullptr);

		/** Returns true once PlanArcPath replaced the points; false after a failed plan or a repath. */
		bool HasArcPath() const
		{
			return ArcPlanState == EArcPlanState::Planned;
		}

		/** Returns true until PlanArcPath runs on the current points: a fresh or repathed path, not a failed plan. */
		bool IsArcPlanPending() const
		{
			return ArcPlanState == EArcPlanState::Pending;
		}

		/** Returns the debug color of a primitive: cyan for a left turn, magenta for a right turn, StraightColor for a straight. */
		static UE_API FColor GetPrimitiveDebugColor(EArcPathPrimitive PrimitiveType, const FColor& StraightColor);

		/** Defines the size and color of the arrows drawn along the start and goal directions. */
		static constexpr float DirectionArrowLengthUU = 160.f;
		static constexpr float DirectionArrowheadLengthUU = 30.f;
		static constexpr float DirectionArrowheadHalfWidthUU = 9.f;
		static inline const FColor DirectionArrowColor = FColor(255, 255, 0);

		struct FDirectionArrowLine
		{
			FVector Start;
			FVector End;
		};

		/** Counts the shaft, then the four head lines that meet at the tip. */
		static constexpr int32 NumDirectionArrowLines = 5;
		using FDirectionArrowLines = TArray<FDirectionArrowLine, TInlineAllocator<NumDirectionArrowLines>>;

		/**
		 * Returns the lines of a direction arrow from Start along Direction. The engine's arrow drawers fix the head at 45 degrees, so the
		 * arrow is built from lines to get a narrower head.
		 */
		static UE_API FDirectionArrowLines GetDirectionArrowLines(const FVector& Start, const FVector& Direction);

		const FPlanResult& GetPlanResult() const
		{
			return PlanResult;
		}

		/** Per path point, the index of the arc path primitive that ends at the point; empty without an arc path. */
		TConstArrayView<int32> GetPrimitiveIndexPerPathPoint() const
		{
			return PrimitiveIndexPerPathPoint;
		}

		/** Returns the start direction the last plan used, or the one the next plan will use before any ran or after a repath. */
		FVector GetStartDirection() const
		{
			return PlannedStartDirection.Get(StartDirection);
		}

		/** Returns the goal direction the plan used: the requested one, or the last string-pulled segment's when the request left it unset. */
		UE_API FVector GetGoalDirection() const;

		/**
		 * Sets the direction the next plan leaves the first point in, normalized; a direction with no length is rejected with a warning.
		 * A repath moves the start but keeps this, so an owner whose agent turned sets its current heading before planning again. Game
		 * thread only, allowed while an asynchronous search fills the path: the search never reads the directions.
		 */
		UE_API void SetStartDirection(const FVector& InStartDirection);

		/**
		 * Sets the goal direction of the next plan; unset means the last string-pulled segment's direction at plan time. Same rules as
		 * SetStartDirection.
		 */
		UE_API void SetGoalDirection(const TOptional<FVector>& InGoalDirection);

		/**
		 * Clears the arc data with the rest of the path. Runs on the pathfinding task for FindPathAsync callers, like the
		 * base's reset of PathPoints, so a path handed to an async query is not read until the query completes.
		 */
		UE_API virtual void ResetForRepath() override;

		/** The base drawing, then each segment in its primitive's color and the start and goal directions. */
		UE_API virtual void DebugDraw(const ANavigationData* NavData
			, const FColor PathColor
			, UCanvas* Canvas
			, const bool bPersistent
			, const float LifeTime
			, const uint32 NextPathPointIndex = 0) const override;

#if ENABLE_VISUAL_LOG
		UE_API virtual void DescribeSelfToVisLogWithCategory(FVisualLogEntry* Snapshot
			, const FLogCategoryBase& LogCategory
			, TOptional<FColor> Color = {}) const override;
#endif // ENABLE_VISUAL_LOG

	private:
		/** Pending until PlanArcPath runs on the current points; a failed plan keeps its result for inspection. */
		enum class EArcPlanState : uint8
		{
			Pending,
			Planned,
			Failed,
		};

		static const TCHAR* GetArcPlanStateName(EArcPlanState State);

		FNavDrivablePathPlanParams PlanParams;
		FVector StartDirection = FVector::ForwardVector;
		TOptional<FVector> GoalDirection;
		/** Hold the directions the last PlanArcPath call used; unset until it runs, and again after ResetForRepath. */
		TOptional<FVector> PlannedStartDirection;
		TOptional<FVector> PlannedGoalDirection;
		FPlanResult PlanResult;
		TArray<int32> PrimitiveIndexPerPathPoint;
		EArcPlanState ArcPlanState = EArcPlanState::Pending;
	};
}

#undef UE_API
