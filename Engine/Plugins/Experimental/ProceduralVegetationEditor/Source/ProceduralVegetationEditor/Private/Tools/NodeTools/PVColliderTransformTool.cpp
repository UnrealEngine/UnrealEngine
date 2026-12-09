// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVColliderTransformTool.h"

#include "ContextObjectStore.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "EngineUtils.h"
#include "Selection.h"

#include "BaseBehaviors/SingleClickBehavior.h"

#include "BaseGizmos/TransformGizmoUtil.h"

#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/Viewport.h"
#include "Helpers/PVMaterialHelpers.h"

#include "Tools/EdModeInteractiveToolsContext.h"

#define LOCTEXT_NAMESPACE "PVColliderTransformTool"

UPVColliderTransformTool::UPVColliderTransformTool()
{
	SetFlags(RF_Transactional);
}

void UPVColliderTransformTool::Setup()
{
	Super::Setup();

	SetupColliderPreviews();

	USingleClickInputBehavior* Behavior = NewObject<USingleClickInputBehavior>(this);
	Behavior->Initialize(this);
	AddInputBehavior(Behavior);

	TransformProxy = NewObject<UTransformProxy>(this);

	CombinedGizmo = UE::TransformGizmoUtil::Create3AxisTransformGizmo(GetToolManager(), this);
	CombinedGizmo->SetActiveTarget(TransformProxy, GetToolManager());
	CombinedGizmo->SetVisibility(false);
	CombinedGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Combined;
	CombinedGizmo->bUseContextGizmoMode = false;
	CombinedGizmo->bUseContextCoordinateSystem = false;

	TransformProxy->OnBeginTransformEdit.AddUObject(this, &UPVColliderTransformTool::OnGizmoTransformBegin);
	TransformProxy->OnTransformChanged.AddUObject(this, &UPVColliderTransformTool::OnGizmoTransformChanged);
	TransformProxy->OnEndTransformEdit.AddUObject(this, &UPVColliderTransformTool::OnGizmoTransformEnd);
}

void UPVColliderTransformTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (GEditor->IsTransactionActive())
	{
		GEditor->EndTransaction();
	}

	ClearColliderPreviews();

	if (CombinedGizmo)
	{
		CombinedGizmo->ClearActiveTarget();
		CombinedGizmo->Shutdown();
		CombinedGizmo = nullptr;
	}

	TransformProxy = nullptr;

	Super::Shutdown(ShutdownType);
}

void UPVColliderTransformTool::OnNodeSettingsChanged(UPCGSettings* InNodeSettings, EPCGChangeType InChangeType)
{
	if (InChangeType == EPCGChangeType::Cosmetic)
	{
		UpdateCollidersTrimOutsideOpacity();
	}
	if (InChangeType == EPCGChangeType::Settings)
	{
		ClearColliderPreviews();
		SetupColliderPreviews();

		if (MeshComponents.IsValidIndex(SelectedComponentIndex) && CombinedGizmo && MeshComponents[SelectedComponentIndex])
		{
			CombinedGizmo->SetVisibility(true);
			CombinedGizmo->ReinitializeGizmoTransform(MeshComponents[SelectedComponentIndex]->GetComponentTransform());
		}
		else if (CombinedGizmo)
		{
			SelectedComponentIndex = INDEX_NONE;
			CombinedGizmo->SetVisibility(false);
		}
	}
}

FInputRayHit UPVColliderTransformTool::IsHitByClick(const FInputDeviceRay& ClickPos)
{
	return FInputRayHit(1.0f);
}

void UPVColliderTransformTool::OnClicked(const FInputDeviceRay& ClickPos)
{
	FViewport* FocusedViewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
	const HHitProxy* HitProxy = FocusedViewport ? FocusedViewport->GetHitProxy(ClickPos.ScreenPosition.X, ClickPos.ScreenPosition.Y) : nullptr;
	if (!HitProxy || !HitProxy->IsA(HActor::StaticGetType()))
	{
		SelectedComponentIndex = INDEX_NONE;
		CombinedGizmo->SetVisibility(false);
		return;
	}

	const HActor* ActorHitProxy = static_cast<const HActor*>(HitProxy);
	if (ActorHitProxy->Actor == PreviewActor)
	{
		const TObjectPtr<const UPrimitiveComponent> HitComponent = ActorHitProxy->PrimComponent;
		SelectedComponentIndex = MeshComponents.IndexOfByPredicate([&](const auto& Comp)
			{
				return Comp == HitComponent;
			}
		);
		if (ensure(SelectedComponentIndex != INDEX_NONE))
		{
			CombinedGizmo->SetVisibility(true);
			CombinedGizmo->SetNewGizmoTransform(ActorHitProxy->PrimComponent->GetComponentTransform());
		}
		else
		{
			CombinedGizmo->SetVisibility(false);
		}
	}
}

void UPVColliderTransformTool::SetupColliderPreviews()
{
	check(PreviewActor);

	const TObjectPtr<UPVObjectInteractionSettings> ObjectInteractionSettings = GetNodeSettings<UPVObjectInteractionSettings>();

	int32 Index = 0;
	for (const FPVColliderParams& Collider : ObjectInteractionSettings->ObjectInteractionSettings.Colliders)
	{
		if (UStaticMesh* ColliderMesh = Collider.Mesh.LoadSynchronous())
		{
			UStaticMeshComponent* PreviewMeshComponent = NewObject<UStaticMeshComponent>(PreviewActor,
				*("ToolPreviewStaticMesh" + FString::FromInt(Index)), RF_Transient);
			PreviewMeshComponent->SetMobility(EComponentMobility::Movable);
			PreviewMeshComponent->SetupAttachment(PreviewActor->GetRootComponent());
			PreviewMeshComponent->SetStaticMesh(ColliderMesh);
			PreviewMeshComponent->SetWorldTransform(Collider.Transform);
			PreviewMeshComponent->RegisterComponent();

			MeshComponents.Add(PreviewMeshComponent);
			
			if (Collider.CollisionType == EPVCollisionType::TRIM_OUTSIDE && Collider.bTranslucent)
			{
				ApplyTrimOutsideMaterial(Index, Collider.Opacity);
			}
		}
		else
		{
			MeshComponents.Add(nullptr);
		}
		++Index;
	}
}

void UPVColliderTransformTool::ClearColliderPreviews()
{
	for (const TObjectPtr<UStaticMeshComponent>& MeshComponent : MeshComponents)
	{
		if (MeshComponent) MeshComponent->DestroyComponent();
	}
	MeshComponents.Empty();
	TrimOutsideMaterialsCache.Empty();
}

void UPVColliderTransformTool::OnGizmoTransformBegin(UTransformProxy* Proxy)
{
	GEditor->BeginTransaction(NSLOCTEXT("PVColliderTransformTool", "MoveComponent", "Move Component"));
	if (NodeSettings)
	{
		NodeSettings->Modify();
	}
}

void UPVColliderTransformTool::OnGizmoTransformChanged(UTransformProxy* Proxy, FTransform NewTransform)
{
	if (SelectedComponentIndex != INDEX_NONE && MeshComponents.IsValidIndex(SelectedComponentIndex) && MeshComponents[SelectedComponentIndex])
	{
		MeshComponents[SelectedComponentIndex]->SetWorldTransform(NewTransform);
		GetNodeSettings<UPVObjectInteractionSettings>()->ObjectInteractionSettings.Colliders[SelectedComponentIndex].Transform = NewTransform;
	}
}

void UPVColliderTransformTool::OnGizmoTransformEnd(UTransformProxy* Proxy)
{
	GEditor->EndTransaction();
	if (NodeSettings)
	{
		NodeSettings->PostEditChange();
	}
}

UMaterialInstanceDynamic* UPVColliderTransformTool::GetTrimOutsideMaterial(const int MeshIndex, const float Opacity)
{
	if (const TObjectPtr<UMaterialInstanceDynamic>* MaterialPtr = TrimOutsideMaterialsCache.Find(MeshIndex))
	{
		if (UMaterialInstanceDynamic* Material = MaterialPtr->Get(); ::IsValid(Material))
		{
			float PreviousOpacity;
			if (Material->GetScalarParameterValue(TEXT("Opacity"), PreviousOpacity))
			{
				if (!FMath::IsNearlyEqual(Opacity,PreviousOpacity))
				{
					Material->SetScalarParameterValue(TEXT("Opacity"), Opacity);
				}
				return Material;
			}
		}
	}

	if (UMaterialInstanceDynamic* Material = PV::Materials::CreateDefaultTranslucentMaterial(this, Opacity))
	{
		TrimOutsideMaterialsCache.Add(MeshIndex, Material);
		return Material;
	}
	return nullptr;
}

void UPVColliderTransformTool::UpdateCollidersTrimOutsideOpacity()
{
	const TArray<FPVColliderParams>& Colliders = GetNodeSettings<UPVObjectInteractionSettings>()->ObjectInteractionSettings.Colliders;
	for (int32 Index = 0; Index < Colliders.Num(); ++Index)
	{
		const FPVColliderParams& Collider = Colliders[Index];
		if (Collider.CollisionType == EPVCollisionType::TRIM_OUTSIDE &&  MeshComponents.IsValidIndex(Index) &&  MeshComponents[Index])
		{
			TObjectPtr<UStaticMeshComponent> PreviewMeshComponent = MeshComponents[Index];
			if (!Collider.bTranslucent)
			{
				// Keep the cached MID (TrimOutsideMaterialsCache) so toggling translucency back on reuses it
				PreviewMeshComponent->EmptyOverrideMaterials();
			}
			else
			{
				ApplyTrimOutsideMaterial(Index, Collider.Opacity);
			}
		}
	}
}

void UPVColliderTransformTool::ApplyTrimOutsideMaterial(const int MeshIndex, const float Opacity)
{
	UStaticMeshComponent* MeshComponent = MeshComponents[MeshIndex];
	check(MeshComponent);
	if (UMaterialInstanceDynamic* Material = GetTrimOutsideMaterial(MeshIndex, Opacity))
	{
		if (MeshComponent->GetMaterial(0) == Material)
		{
			return;
		}
		const int32 NumMaterials = MeshComponent->GetNumMaterials();
		for (int32 SlotIndex = 0; SlotIndex < NumMaterials; ++SlotIndex)
	    {
	        MeshComponent->SetMaterial(SlotIndex, Material);
	    }
	}
}

#undef LOCTEXT_NAMESPACE
