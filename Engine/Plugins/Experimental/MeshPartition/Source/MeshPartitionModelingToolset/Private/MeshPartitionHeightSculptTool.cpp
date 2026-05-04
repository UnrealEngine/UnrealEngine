// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionHeightSculptTool.h"

#include "InteractiveToolManager.h"
#include "ModelingToolTargetUtil.h"
#include "Sculpting/HeightBrushes.h"
#include "ToolContextInterfaces.h" // FToolBuilderState

#include "MeshPartitionModifierToolTarget.h"

#define LOCTEXT_NAMESPACE "UMegaMeshVertexSculptTool"

namespace UE::MeshPartition
{
namespace HeightSculptToolLocals
{
	// For use with saving out separate defaults for inherited property sets.
	// Not to be confused with GetPropertyCacheIdentifier() which exists so that
	// the base class tool and this tool have separate caches.
	static const FString PropertyCacheIdOverride = TEXT("MeshPartition::UHeightSculptTool::LocalOverride");
}
UMeshSurfacePointTool* UHeightSculptToolBuilder::CreateNewTool(const FToolBuilderState& SceneState) const
{
	MeshPartition::UHeightSculptTool* SculptTool = NewObject<MeshPartition::UHeightSculptTool>(SceneState.ToolManager);
	SculptTool->SetWorld(SceneState.World);
	SculptTool->SetDefaultPrimaryBrushID(DefaultPrimaryBrushID);
	return SculptTool;
}

bool UHeightSculptTool::GetAllowStandardEditorGizmos()
{
	return ToolSettingsProperties && ToolSettingsProperties->bAllowEditorGizmo;
}

void UHeightSculptTool::Setup()
{
	// Add our extra properties before the Super call, to have them up top.
	HeightSculptProperties = NewObject<MeshPartition::UHeightSculptToolProperties>(this);
	HeightSculptProperties->RestoreProperties(this, GetPropertyCacheIdentifier());
	AddToolPropertySource(HeightSculptProperties);

	ToolSettingsProperties = NewObject<MeshPartition::UHeightSculptToolSettingsProperties>(this);
	ToolSettingsProperties->RestoreProperties(this, GetPropertyCacheIdentifier());
	AddToolPropertySource(ToolSettingsProperties);

	Super::Setup();

	// Symmetry does not make sense on a landscape. It could potentially make sense
	// for spherical height sculpt, but for now we explicitly disable symmetry support.
	if (SymmetryProperties)
	{
		SymmetryProperties->bEnableSymmetry = false;
	}
	SetToolPropertySourceEnabled(UMeshVertexSculptTool::SymmetryProperties, false);
	// have to update this because it might have been set in Setup before watcher update
	bApplySymmetry = false;

	// Reinitialize from target if needed
	if (ensure(GizmoProperties) && HeightSculptProperties->bInitializeReferenceTransformFromTarget && Target)
	{
		FTransform TransformToUse = UE::ToolTarget::GetLocalToWorldTransform(Target);
		GizmoProperties->Position = TransformToUse.GetLocation();
		GizmoProperties->Rotation = TransformToUse.GetRotation();
	}

	if (const UEditableModifierToolTarget* ModifierTarget = Cast<UEditableModifierToolTarget>(Target))
	{
		ModifierTarget->ConfigurePreviewForRendering(DynamicMeshComponent);
	}

	ViewProperties->MaterialMode = EMeshEditingMaterialModes::ExistingMaterial;
	SculptProperties->bLockBoundaries = true;
	
	// Use PropertyCacheIdOverride to restore a separate cache for changed defaults of inherited property sets.
	ViewProperties->RestoreProperties(this, HeightSculptToolLocals::PropertyCacheIdOverride);
}

void UHeightSculptTool::Shutdown(EToolShutdownType ShutdownType)
{
	HeightSculptProperties->SaveProperties(this, GetPropertyCacheIdentifier());
	HeightSculptProperties = nullptr;

	ToolSettingsProperties->SaveProperties(this, GetPropertyCacheIdentifier());
	ToolSettingsProperties = nullptr;

	Super::Shutdown(ShutdownType);
	
	// Use PropertyCacheIdOverride to save a separate cache for changed defaults of inherited property sets.
	ViewProperties->SaveProperties(this, HeightSculptToolLocals::PropertyCacheIdOverride);
}


void UHeightSculptTool::RegisterBrushes()
{
	using namespace UE::Geometry;

	Super::RegisterBrushes();

	ensure(HeightSculptProperties); // Should be initialized before creating the brushes

	// register height brushes
	RegisterBrushType((int32)EBrushType::HeightSculpt, LOCTEXT("HeightBrush", "HeightSculpt"),
		MakeUnique<FLambdaMeshSculptBrushOpFactory>([this]() { return MakeUnique<UE::Geometry::FHeightSculptBrushOp>(HeightSculptProperties); }),
		NewObject<UMeshSculptBrushOpProps>(this, UE::Geometry::FHeightSculptBrushOp::GetPropertiesClass()));
	RegisterBrushType((int32)EBrushType::HeightSmooth, LOCTEXT("SmoothHeightBrush", "HeightSmooth"), 
		MakeUnique<FLambdaMeshSculptBrushOpFactory>([this]() { return MakeUnique<UE::Geometry::FHeightSmoothBrushOp>(HeightSculptProperties); }),
		NewObject<UMeshSculptBrushOpProps>(this, UE::Geometry::FHeightSmoothBrushOp::GetPropertiesClass( true)));
	RegisterBrushType((int32)EBrushType::HeightFlatten, LOCTEXT("FlattenHeightBrush", "HeightFlatten"), 
		MakeUnique<FLambdaMeshSculptBrushOpFactory>([this]() { return MakeUnique<UE::Geometry::FHeightFlattenBrushOp>(HeightSculptProperties); }),
		NewObject<UMeshSculptBrushOpProps>(this, UE::Geometry::FHeightFlattenBrushOp::GetPropertiesClass()));
	RegisterBrushType((int32)EBrushType::HeightZero, LOCTEXT("ZeroHeightBrush", "HeightZero"), 
		MakeUnique<FLambdaMeshSculptBrushOpFactory>([this]() { return MakeUnique<UE::Geometry::FHeightEraseBrushOp>(HeightSculptProperties); }),
		NewObject<UMeshSculptBrushOpProps>(this, UE::Geometry::FHeightEraseBrushOp::GetPropertiesClass()));
	RegisterBrushType((int32)EBrushType::SlopeErode, LOCTEXT("SlopeErodeBrush", "SlopeErode"),
		MakeUnique<FLambdaMeshSculptBrushOpFactory>([this]() { return MakeUnique<UE::Geometry::FSlopeErodeBrushOp>(HeightSculptProperties); }),
		NewObject<UMeshSculptBrushOpProps>(this, UE::Geometry::FSlopeErodeBrushOp::GetPropertiesClass()));
	RegisterSecondaryBrushType((int32)EBrushType::HeightSmooth, LOCTEXT("SecondarySmoothHeightBrush", "HeightSmooth"),
		MakeUnique<FLambdaMeshSculptBrushOpFactory>([this]() { return MakeUnique<UE::Geometry::FHeightSmoothBrushOp>(HeightSculptProperties); }),
		NewObject<UMeshSculptBrushOpProps>(this, UE::Geometry::FHeightSmoothBrushOp::GetPropertiesClass( false)));
}

FString UHeightSculptTool::GetPropertyCacheIdentifier() const
{
	return TEXT("MeshPartition::UHeightSculptTool");
}

bool UHeightSculptTool::RequireConnectivityToHitPointInStamp() const
{
	return bHaveHeightBrushActive && HeightSculptProperties && HeightSculptProperties->bRequireConnectivity;
}

void UHeightSculptTool::UpdateBrushType(int32 BrushID)
{
	bHaveHeightBrushActive = BrushID >= (int32)EMeshVertexSculptBrushType::LastValue;
	SetToolPropertySourceEnabled(HeightSculptProperties, bHaveHeightBrushActive);
	bDrawWorkPlaneGridLines = !bHaveHeightBrushActive || HeightSculptProperties->ReferenceSurface == EHeightSculptReferenceSurface::Plane;
	SetActiveSecondaryBrushType(bHaveHeightBrushActive ?
		// Use our own secondary brush if we're using a height brush
		(int32)EBrushType::HeightSmooth
		// Our base class (the vertex sculpt tool) uses 0 for the default secondary brush id
		: 0);

	Super::UpdateBrushType(BrushID);
}

bool UHeightSculptTool::ShowWorkPlane() const
{
	if (GizmoProperties && !GizmoProperties->bShowPlane)
	{
		return false;
	}
	if (PrimaryBrushOp
		&& (PrimaryBrushOp->GetReferencePlaneType() == FMeshSculptBrushOp::EReferencePlaneType::WorkPlane
			|| PrimaryBrushOp->GetStampAlignmentType() == FMeshSculptBrushOp::EStampAlignmentType::ReferencePlane
			|| PrimaryBrushOp->GetStampAlignmentType() == FMeshSculptBrushOp::EStampAlignmentType::ReferenceSphere))
	{
		return true;
	}
	return Super::ShowWorkPlane();
}
} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE