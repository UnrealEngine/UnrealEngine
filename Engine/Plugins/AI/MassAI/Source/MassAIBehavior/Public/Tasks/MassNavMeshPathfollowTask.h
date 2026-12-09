// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavQueryFilter.h"
#include "MassMovementTypes.h"
#include "MassNavigationTypes.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassStateTreeExecutionContext.h"
#include "MassStateTreeTypes.h"
#include "Templates/SubclassOf.h"
#include "MassNavMeshPathfollowTask.generated.h"

#define UE_API MASSAIBEHAVIOR_API

class ANavigationData;
class UNavigationQueryFilter;
struct FMassActorFragment;
struct FMassNavMeshPendingPathQuery;
struct FPathFindingResult;
struct FTransformFragment;
struct FMassMoveTargetFragment;
struct FAgentRadiusFragment;
struct FAgentHeightFragment;
struct FMassTransformHeightAboveFeetFragment;
struct FMassMovementParameters;
struct FMassDesiredMovementFragment;

/** FMassNavMeshPathFollowTask movement parameters */
USTRUCT()
struct FMassNavMeshPathFollowTaskInstanceData
{ 
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = Input)
	FMassTargetLocation TargetLocation;

	UPROPERTY(EditAnywhere, Category = Parameter)
	FMassMovementStyleRef MovementStyle;

	UPROPERTY(EditAnywhere, Category = Parameter)
	float SpeedScale = 1.f;
	
	/** Maximum width of the corridor to use. */
	UPROPERTY(EditAnywhere, Category = Parameter)
    float CorridorWidth = 600.f;

	/** Amount to offset corridor sides from navmesh borders. Used to keep movement away for navmesh borders. */
	UPROPERTY(EditAnywhere, Category = Parameter)
	float OffsetFromBoundaries = 10.f;

	/** Offset applied at path corners that touch corridor walls. Unlike OffsetFromBoundaries
	 *  (global string-pull bias), this only pushes corner points inward along their portal. */
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0.0"))
	float OffsetCornersFromBoundaries = 0.f;

	/** Distance from the end of path used to confirm that the destination is reached. */
	UPROPERTY(EditAnywhere, Category = Parameter)
	float EndDistanceThreshold = 20.f;

	/**
	 * 2D distance from the start of a nav link at which the agent has reached it and starts using the link.
	 * When not overridden, UMassBehaviorSettings::NavLinkAcceptanceRadius is used.
	 */
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (EditCondition = "bOverrideNavLinkAcceptanceRadius", ClampMin = "0.0"))
	float NavLinkAcceptanceRadius = 0.f;

	UPROPERTY(EditAnywhere, Category = Parameter, meta = (InlineEditConditionToggle))
	bool bOverrideNavLinkAcceptanceRadius = false;

	/**
	 * While the move target waits at a nav link for the agent to reach it, time the agent may go without getting closer before the task
	 * fails as blocked, like UPathFollowingComponent's block detection. Zero waits indefinitely.
	 */
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0.0", Units = "s"))
	float NavLinkBlockTimeout = 5.f;

	/**
	 * Whether custom nav links get OnLinkMoveStarted / OnLinkMoveFinished, with the entity's actor as the moving agent, and their own reach
	 * condition, if any, is asked before using them. Off, they are walked like simple links.
	 * Many custom links expect a UPathFollowingComponent as the agent and ignore or reject an actor, so only turn this on for links made to
	 * take one.
	 * Like UPathFollowingComponent, the agent goes to the link start and stands there while a link's reach condition (HasReachedLinkStart)
	 * is asked, so the condition must accept an agent standing at the link start. One that keeps refusing it fails the task as blocked after
	 * NavLinkBlockTimeout, with a warning naming the link.
	 * An entity has to have an actor to be passed to a link, so one without, e.g. at a LOD that Mass representation spawns no actor for,
	 * walks custom links like simple ones, as with this off.
	 */
	UPROPERTY(EditAnywhere, Category = Parameter)
	bool bNotifyCustomNavLinks = false;

	/**
	 * Filter for the path query, like an AI controller's default navigation filter class, built for the entity's actor for each path. Without
	 * one, the nav data's default filter applies. Off the game thread, a path with one starts a frame later, as the query is made on the game
	 * thread. See UE::MassNavigation::MakeAgentPathQuery.
	 */
	UPROPERTY(EditAnywhere, Category = Parameter)
	TSubclassOf<UNavigationQueryFilter> FilterClass;

	/** Path query made on the game thread, which the task follows once it is done. */
	TSharedPtr<FMassNavMeshPendingPathQuery> PendingPathQuery;
};

/** Finds a path to TargetLocation, requests a short path, starts a move action and follow the path by updating the short path when needed. */ 
USTRUCT(meta = (DisplayName = "NavMesh Path Follow"))
struct FMassNavMeshPathFollowTask : public FMassStateTreeTaskBase
{
	GENERATED_BODY()

protected:
	UE_API virtual bool Link(FStateTreeLinker& Linker) override;
	UE_API virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;
	virtual const UStruct* GetInstanceDataType() const override { return FMassNavMeshPathFollowTaskInstanceData::StaticStruct(); };

	enum class ERequestPathResult : uint8
	{
		Requested,
		Failed,
		/** The query is made on the game thread, and the task is woken up to follow the path once it is done. */
		WaitingForGameThread
	};

	/**
	 * Finds a path to InTargetLocation and starts following it. A query with FilterClass, whose filter runs game code, is made on the game
	 * thread, as AI controllers make theirs, so off it the agent stands until the query is done there.
	 */
	UE_API ERequestPathResult RequestPath(FStateTreeExecutionContext& Context, const FMassTargetLocation& InTargetLocation) const;

	/** Starts following the path of PendingPathQuery, once it is done. */
	UE_API ERequestPathResult FollowPendingPath(FStateTreeExecutionContext& Context) const;

	/**
	 * Starts following the path Result found from AgentNavLocation on NavData.
	 * @param QueryFilter The filter the path was found with; null is the nav data's default.
	 * @param PendingPathQuery The query the path was found by on the game thread, which readied the path and built its corridor there too;
	 *	null for a path found here.
	 */
	UE_API bool FollowPath(FStateTreeExecutionContext& Context, const FMassTargetLocation& InTargetLocation, const ANavigationData& NavData,
		FPathFindingResult& Result, const FSharedConstNavQueryFilter& QueryFilter, const FVector& AgentNavLocation,
		FMassNavMeshPendingPathQuery* PendingPathQuery) const;

	/** The task status for a path request that returned RequestResult. */
	UE_API EStateTreeRunStatus GetRequestPathStatus(FStateTreeExecutionContext& Context, const ERequestPathResult RequestResult) const;
	UE_API bool UpdateShortPath(FStateTreeExecutionContext& Context) const;

	/** Requests the short path starting at StartPortalIndex of the cached path corridor. */
	UE_API void RequestShortPathFromPortal(FStateTreeExecutionContext& Context, const int32 StartPortalIndex, const uint8 NumLeadingPoints) const;

	/** Records that the agent reached PortalIndex of the cached path corridor, entering the sections starting there or before. */
	UE_API void ReachPortal(FStateTreeExecutionContext& Context, const int32 PortalIndex) const;

	/** Sends OnLinkMoveStarted to the custom nav link crossed by Section, mirroring UPathFollowingComponent::StartUsingCustomLink. */
	UE_API void StartUsingCustomNavLink(FStateTreeExecutionContext& Context, const FMassNavMeshPathSection& Section) const;

	/** Sends OnLinkMoveFinished to the custom nav link that accepted a custom move, if any. */
	UE_API void FinishUsingCustomNavLink(FStateTreeExecutionContext& Context) const;

	/**
	 * Where the short path that just ended reached the start of a custom nav link, whether the link's own reach condition, if it has one,
	 * takes the agent as there too, as UPathFollowingComponent asks it. The link is asked on the game thread, so this returns false until
	 * it has answered; the task is woken up again then.
	 * @param bOutBlocked Set when the link kept refusing while the agent got no closer for NavLinkBlockTimeout.
	 */
	UE_API bool HasReachedCustomNavLinkStart(FStateTreeExecutionContext& Context, bool& bOutBlocked) const;

	/** Queues asking the custom link of LinkSection on the game thread whether it takes the agent as at its start, into ReachCheck. */
	UE_API void AskCustomNavLinkReachCondition(FStateTreeExecutionContext& Context, const FMassNavMeshPathSection& LinkSection,
		const TSharedRef<FMassNavMeshCustomNavLinkReachCheck>& ReachCheck) const;

	UE_API virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	UE_API virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;
	UE_API virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FTransformFragment> TransformHandle;
	TStateTreeExternalDataHandle<FMassMoveTargetFragment> MoveTargetHandle;
	TStateTreeExternalDataHandle<FAgentRadiusFragment> AgentRadiusHandle;
	TStateTreeExternalDataHandle<FAgentHeightFragment> AgentHeightHandle;
	/** Read for where the agent's feet are, see UE::MassNavigation::GetTransformHeightAboveFeet. */
	TStateTreeExternalDataHandle<FMassTransformHeightAboveFeetFragment, EStateTreeExternalDataRequirement::Optional> HeightAboveFeetHandle;
	TStateTreeExternalDataHandle<FMassDesiredMovementFragment> DesiredMovementHandle;
	TStateTreeExternalDataHandle<FMassMovementParameters> MovementParamsHandle;
	/** Read for the path query, which asks custom nav links about the entity's actor. */
	TStateTreeExternalDataHandle<FMassActorFragment, EStateTreeExternalDataRequirement::Optional> ActorHandle;

	// Hold a small part of a navmesh path
	TStateTreeExternalDataHandle<FMassNavMeshShortPathFragment> ShortPathHandle;

	TStateTreeExternalDataHandle<FMassNavMeshCachedPathFragment> CachedPathHandle;
};

#undef UE_API
