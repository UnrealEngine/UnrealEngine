// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GridSampleGrassExclusionComponent.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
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

#if WITH_EDITOR
void UGridSampleGrassExclusionComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	// A new custom outline starts as a copy of the mesh footprint, ready to edit.
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UGridSampleGrassExclusionComponent, Shape) && Shape == EGridSampleGrassExclusionShape::CustomOutline && OutlinePoints.IsEmpty())
	{
		FitOutlineToMesh();
	}
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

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

void UGridSampleGrassExclusionComponent::SetShape(EGridSampleGrassExclusionShape InShape)
{
	if (Shape != InShape)
	{
		Shape = InShape;
		RefreshExclusion();
	}
}

void UGridSampleGrassExclusionComponent::SetUpdateRate(EGridSampleGrassExclusionUpdateRate InUpdateRate)
{
	// Read on the next move, so nothing needs a refresh here.
	UpdateRate = InUpdateRate;
}

void UGridSampleGrassExclusionComponent::SetTightFootprint(bool bInTightFootprint)
{
	// Stored only so old Blueprints read back what they set.
	bTightFootprint = bInTightFootprint;
}

void UGridSampleGrassExclusionComponent::SetOutlinePoints(const TArray<FVector2D>& InOutlinePoints)
{
	if (OutlinePoints != InOutlinePoints)
	{
		OutlinePoints = InOutlinePoints;
		RefreshExclusion();
	}
}

void UGridSampleGrassExclusionComponent::FitOutlineToMesh()
{
	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}
	TArray<GridSampleGrassExclusion::FMeshInstance> Meshes;
	TInlineComponentArray<UMeshComponent*> MeshComponents(Owner);
	for (UMeshComponent* Mesh : MeshComponents)
	{
		if (GridSampleGrassExclusion::IsFootprintMesh(Mesh))
		{
			const UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(Mesh);
			// A bent spline mesh no longer matches its asset, so it is traced as its bounds box.
			UStaticMesh* StaticMesh = StaticMeshComponent && !Mesh->IsA<USplineMeshComponent>() ? StaticMeshComponent->GetStaticMesh().Get() : nullptr;
			const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Mesh);
			if (!Instances)
			{
				Meshes.Emplace(StaticMesh, Mesh->CalcBounds(FTransform::Identity).GetBox(), Mesh->GetComponentTransform());
				continue;
			}
			for (int32 InstanceIndex = 0; StaticMesh && InstanceIndex < Instances->GetInstanceCount(); ++InstanceIndex)
			{
				FTransform InstanceTransform;
				if (Instances->GetInstanceTransform(InstanceIndex, InstanceTransform, true))
				{
					Meshes.Emplace(StaticMesh, StaticMesh->GetBoundingBox(), InstanceTransform);
				}
			}
		}
	}
	TArray<FVector2D> Points;
	if (GridSampleGrassExclusion::TraceMeshOutline(Meshes, Owner->GetActorTransform(), Points))
	{
		Modify();
		Shape = EGridSampleGrassExclusionShape::CustomOutline;
		OutlinePoints = MoveTemp(Points);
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

void UGridSampleGrassExclusionComponent::SetFadeStartGap(float InFadeStartGapCm)
{
	const float NewFadeStartGapCm = FMath::Max(InFadeStartGapCm, 0.0f);
	if (FadeStartGapCm != NewFadeStartGapCm)
	{
		FadeStartGapCm = NewFadeStartGapCm;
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
	GridSampleGrassExclusion::RequestActorRebuild(GetOwner(), GridSampleGrassExclusion::GetUpdateFrameInterval(UpdateRate));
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
		Mesh->TransformUpdated.AddWeakLambda(this, [this](USceneComponent*, EUpdateTransformFlags, ETeleportType) { OnOwnerMoved(); });
	}
	USceneComponent* Root = GetOwner()->GetRootComponent();
	if (Root && !Root->IsA<UMeshComponent>())
	{
		ObservedRoot = Root;
		Root->TransformUpdated.AddWeakLambda(this, [this](USceneComponent*, EUpdateTransformFlags, ETeleportType) { OnOwnerMoved(); });
	}
}

void UGridSampleGrassExclusionComponent::OnOwnerMoved()
{
	// Moving a disabled exclusion does not need a footprint scan.
	if (!bEnabled)
	{
		return;
	}
	GridSampleGrassExclusion::RequestActorRebuild(GetOwner(), GridSampleGrassExclusion::GetUpdateFrameInterval(UpdateRate));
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
	if (USceneComponent* Root = ObservedRoot.Get())
	{
		Root->TransformUpdated.RemoveAll(this);
	}
	ObservedRoot.Reset();
}
