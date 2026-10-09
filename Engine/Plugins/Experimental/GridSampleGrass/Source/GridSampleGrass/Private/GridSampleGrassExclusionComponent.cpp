// Copyright Epic Games, Inc. All Rights Reserved.

#include "GridSampleGrassExclusionComponent.h"

#include "Components/MeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GridSampleGrassExclusion.h"
#include "Misc/App.h"
#include "TimerManager.h"
#if WITH_EDITOR
#include "Editor.h"
#endif

void UGridSampleGrassExclusionComponent::OnRegister()
{
	Super::OnRegister();
	GridSampleGrassExclusion::AddExclusionOwner(GetOwner());
	UpdateMovementSubscriptions();
#if WITH_EDITOR
	// Editor worlds never call BeginPlay, and construction scripts can add meshes after this component registers.
	if (GEditor && GetWorld() && !GetWorld()->IsGameWorld())
	{
		RefreshOnNextTick(*GEditor->GetTimerManager());
	}
#endif
	// Rate limited like movement, so streaming many exclusion actors in at once costs one update per interval.
	GridSampleGrassExclusion::RequestActorRebuild(GetOwner());
}

void UGridSampleGrassExclusionComponent::BeginPlay()
{
	Super::BeginPlay();
	// Blueprint meshes of a spawned actor are created after this component registers.
	UpdateMovementSubscriptions();
	// The owner's Blueprint BeginPlay graph runs after this, so look again once it has added its meshes.
	if (UWorld* World = GetWorld())
	{
		RefreshOnNextTick(World->GetTimerManager());
	}
}

void UGridSampleGrassExclusionComponent::OnUnregister()
{
	ClearMovementSubscriptions();
	GridSampleGrassExclusion::RemoveExclusionOwner(GetOwner());
	GridSampleGrassExclusion::RequestActorRebuild(GetOwner());
	Super::OnUnregister();
}

void UGridSampleGrassExclusionComponent::SetEnabled(bool bInEnabled)
{
	if (bEnabled != bInEnabled)
	{
		bEnabled = bInEnabled;
		RefreshExclusion();
	}
}

void UGridSampleGrassExclusionComponent::SetEdgeOffsetCm(float InEdgeOffsetCm)
{
	if (EdgeOffsetCm != InEdgeOffsetCm)
	{
		EdgeOffsetCm = InEdgeOffsetCm;
		RefreshExclusion();
	}
}

void UGridSampleGrassExclusionComponent::SetTightFootprint(bool bInTightFootprint)
{
	if (bTightFootprint != bInTightFootprint)
	{
		bTightFootprint = bInTightFootprint;
		RefreshExclusion();
	}
}

void UGridSampleGrassExclusionComponent::SetOnlyNearGround(bool bInOnlyNearGround, float InMaxGroundGapCm)
{
	const float NewMaxGroundGapCm = FMath::Max(InMaxGroundGapCm, 0.0f);
	if (bOnlyNearGround != bInOnlyNearGround || MaxGroundGapCm != NewMaxGroundGapCm)
	{
		bOnlyNearGround = bInOnlyNearGround;
		MaxGroundGapCm = NewMaxGroundGapCm;
		RefreshExclusion();
	}
}

void UGridSampleGrassExclusionComponent::RefreshOnNextTick(FTimerManager& TimerManager)
{
	TimerManager.SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		if (IsRegistered())
		{
			UpdateMovementSubscriptions();
			GridSampleGrassExclusion::RequestActorRebuild(GetOwner());
		}
	}));
}

void UGridSampleGrassExclusionComponent::RefreshExclusion()
{
	UpdateMovementSubscriptions();
	GridSampleGrassExclusion::RequestActorRebuild(GetOwner());
}

void UGridSampleGrassExclusionComponent::UpdateMovementSubscriptions()
{
	ClearMovementSubscriptions();
	// Processes that cannot render never build exclusions, so they need no movement events.
	if (!IsRegistered() || !GetOwner() || !FApp::CanEverRender())
	{
		return;
	}
	// A root move reaches every attached mesh, so watching the meshes also covers the root.
	TInlineComponentArray<UMeshComponent*> Meshes(GetOwner());
	for (UMeshComponent* Mesh : Meshes)
	{
		ObservedMeshes.Add(Mesh);
		// Moving a disabled exclusion does not need a footprint scan.
		Mesh->TransformUpdated.AddWeakLambda(this, [this](USceneComponent*, EUpdateTransformFlags, ETeleportType)
		{
			if (bEnabled)
			{
				GridSampleGrassExclusion::RequestActorRebuild(GetOwner());
			}
		});
	}
}

void UGridSampleGrassExclusionComponent::ClearMovementSubscriptions()
{
	for (const TWeakObjectPtr<UMeshComponent>& Mesh : ObservedMeshes)
	{
		if (UMeshComponent* Observed = Mesh.Get())
		{
			Observed->TransformUpdated.RemoveAll(this);
		}
	}
	ObservedMeshes.Reset();
}
