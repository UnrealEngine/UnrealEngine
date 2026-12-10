// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestingActor.h"
#include "NavDrivablePathTestRenderingComponent.h"
#include "NavDrivablePathArcNavMeshPath.h"
#include "Containers/ArrayView.h"
#include "Math/Box.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/NavTestRenderingComponent.h"
#include "NavMesh/RecastNavMesh.h"
#include "UObject/UnrealType.h"

namespace
{
	/** Returns the box of the navmesh polygons the drawing outlines: the plan's corridor and free space and the rejected corridors. */
	FBox ComputePlanPolygonBounds(const UE::NavDrivablePath::FArcNavMeshPath& Path, const UE::NavDrivablePath::FPlanDebugGeometry& Geometry)
	{
		FBox Bounds(ForceInit);
#if WITH_RECAST
		const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(Path.GetNavigationDataUsed());
		if (NavMesh == nullptr)
		{
			return Bounds;
		}

		TArray<FVector> Vertices;
		const auto AddPolyVertices = [NavMesh, &Bounds, &Vertices](const TConstArrayView<NavNodeRef> Polys)
		{
			for (const NavNodeRef PolyRef : Polys)
			{
				Vertices.Reset();
				if (NavMesh->GetPolyVerts(PolyRef, Vertices))
				{
					for (const FVector& Vertex : Vertices)
					{
						Bounds += Vertex;
					}
				}
			}
		};

		AddPolyVertices(Path.GetPlanResult().PathCorridor);
		AddPolyVertices(Path.GetPlanResult().FreeSpacePolys);
		for (const TArray<NavNodeRef>& Corridor : Geometry.RejectedCorridors)
		{
			AddPolyVertices(Corridor);
		}
#endif // WITH_RECAST

		return Bounds;
	}
}

ANavDrivablePathTestingActor::ANavDrivablePathTestingActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
#if WITH_EDITORONLY_DATA
	RenderingComponent = CreateDefaultSubobject<UNavDrivablePathTestRenderingComponent>(TEXT("ArcPathRenderComp"));
	RenderingComponent->SetupAttachment(RootComponent);
#endif // WITH_EDITORONLY_DATA
}

FPathFindingQuery ANavDrivablePathTestingActor::BuildPathFindingQuery(const ANavigationTestingActor* const Goal) const
{
	FPathFindingQuery Query = Super::BuildPathFindingQuery(Goal);
	if (Query.NavData.IsValid())
	{
		TOptional<FVector> GoalDirection;
		if (bUseGoalActorForwardVector)
		{
			GoalDirection = Goal->GetActorForwardVector();
		}

		UE::NavDrivablePath::FArcNavMeshPath::CreateForQuery(Query, PlanParams, GetActorForwardVector(), GoalDirection);
	}

	return Query;
}

void ANavDrivablePathTestingActor::SearchPathTo(ANavigationTestingActor* const Goal)
{
	const FNavPathSharedPtr PathBeforeSearch = LastPath;
	Super::SearchPathTo(Goal);
	// The base returns without a search for a null goal or no navigation data, leaving LastPath as it was, and its goal with it.
	if (LastPath != PathBeforeSearch)
	{
		LastSearchGoal = Goal;
	}

	SyncPlanStateWithLastPath();
}

void ANavDrivablePathTestingActor::OnPathEvent(FNavigationPath* const InvalidatedPath, const ENavPathEvent::Type Event)
{
	// The base has restored the corner offset on a repath's refilled points and refreshed its status by now. A viewport that is not
	// real-time ticks no actor, so the plan cannot wait for a tick.
	Super::OnPathEvent(InvalidatedPath, Event);
	SyncPlanStateWithLastPath();
}

void ANavDrivablePathTestingActor::ClearLastPath()
{
	Super::ClearLastPath();
	SyncPlanStateWithLastPath();
}

void ANavDrivablePathTestingActor::SyncPlanStateWithLastPath()
{
	// A repath the navigation system runs in place keeps LastPath's identity but refills its points and leaves the arc plan pending.
	// A failed repath leaves the path invalid with the plan pending; tracking the validity clears the plan state once instead of every tick.
	using UE::NavDrivablePath::FArcNavMeshPath;
	const FArcNavMeshPath* const Path = LastPath.IsValid() ? LastPath->CastPath<FArcNavMeshPath>() : nullptr;
	const bool bPathIsValid = Path != nullptr && Path->IsValid();
	const bool bRepathedInPlace = bPathIsValid && Path->IsArcPlanPending();
	const bool bSamePath = LastPath.IsValid() ? LastSeenPath.Pin() == LastPath : bLastSeenPathWasNull;
	if (!bRepathedInPlace && bSamePath && bLastSeenPathWasValid == bPathIsValid)
	{
		return;
	}

	PlanLastPath();
}

void ANavDrivablePathTestingActor::PlanLastPath()
{
	PlanStats = FNavDrivablePathPlanStats();
	bHasArcPath = false;
	PlanDebugGeometry = UE::NavDrivablePath::FPlanDebugGeometry();
	PlanPolygonBounds = FBox(ForceInit);
	NavMeshPathPoints.Reset();
	using UE::NavDrivablePath::FArcNavMeshPath;
	FArcNavMeshPath* const Path = LastPath.IsValid() ? LastPath->CastPath<FArcNavMeshPath>() : nullptr;
	const bool bPathIsValid = Path != nullptr && Path->IsValid();
	if (bPathIsValid)
	{
		NavMeshPathPoints = Path->GetPathPoints();
		// A repath keeps the directions the query was built with, and either actor may have turned since.
		Path->SetStartDirection(GetActorForwardVector());
		TOptional<FVector> GoalDirection;
		if (bUseGoalActorForwardVector && LastSearchGoal.IsValid())
		{
			GoalDirection = LastSearchGoal->GetActorForwardVector();
		}

		Path->SetGoalDirection(GoalDirection);
		// The base's PathCost keeps the search's cost; the planned path itself reports 0, since its corridor carries no costs.
		bHasArcPath = Path->PlanArcPath(bRecordPlanDebugGeometry ? &PlanDebugGeometry : nullptr);
		PlanStats = Path->GetPlanResult().Stats;
		PlanPolygonBounds = ComputePlanPolygonBounds(*Path, PlanDebugGeometry);
	}

	LastSeenPath = LastPath;
	bLastSeenPathWasNull = !LastPath.IsValid();
	bLastSeenPathWasValid = bPathIsValid;
	MarkDrawingDirty();
}

void ANavDrivablePathTestingActor::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();
	ApplyEnginePathDrawing();
}

#if WITH_EDITOR
void ANavDrivablePathTestingActor::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	// MemberProperty names the actor's property when a field of PlanParams changed.
	const FName MemberName = PropertyChangedEvent.MemberProperty != nullptr ? PropertyChangedEvent.MemberProperty->GetFName() : NAME_None;
	if (MemberName == GET_MEMBER_NAME_CHECKED(ANavDrivablePathTestingActor, PlanParams)
		|| MemberName == GET_MEMBER_NAME_CHECKED(ANavDrivablePathTestingActor, bUseGoalActorForwardVector)
		|| MemberName == GET_MEMBER_NAME_CHECKED(ANavDrivablePathTestingActor, bRecordPlanDebugGeometry))
	{
		UpdatePathfinding();
	}
	else if (MemberName == GET_MEMBER_NAME_CHECKED(ANavDrivablePathTestingActor, bDrawEnginePath))
	{
		ApplyEnginePathDrawing();
	}
	else
	{
		// Every other property of this class is a bDraw toggle; an edit of a base property, or an undo or a paste reporting no property,
		// costs one more CreateDebugSceneProxy. The base's PostEditUndo searches a pair again or drops an unpaired actor's path.
		MarkDrawingDirty();
	}
}
#endif // WITH_EDITOR

void ANavDrivablePathTestingActor::MarkDrawingDirty()
{
#if WITH_EDITORONLY_DATA
	if (RenderingComponent)
	{
		RenderingComponent->MarkRenderStateDirty();
	}

	// The base's proxy copies the path points when it is built, and the plan replaces them after the base's own refresh.
	if (UNavTestRenderingComponent* const EngineRenderingComponent = GetEdRenderComp())
	{
		EngineRenderingComponent->MarkRenderStateDirty();
	}
#endif // WITH_EDITORONLY_DATA
}

void ANavDrivablePathTestingActor::ApplyEnginePathDrawing()
{
#if WITH_EDITORONLY_DATA
	UNavTestRenderingComponent* const EngineRenderingComponent = GetEdRenderComp();
	// An actor outside a world, the class default object included, registers nothing, so it has nothing to show or hide.
	const bool bShouldBeRegistered = bDrawEnginePath && HasActorRegisteredAllComponents();
	if (EngineRenderingComponent == nullptr || EngineRenderingComponent->IsRegistered() == bShouldBeRegistered)
	{
		return;
	}

	if (bShouldBeRegistered)
	{
		EngineRenderingComponent->RegisterComponent();
	}
	else
	{
		EngineRenderingComponent->UnregisterComponent();
	}
#endif // WITH_EDITORONLY_DATA
}
