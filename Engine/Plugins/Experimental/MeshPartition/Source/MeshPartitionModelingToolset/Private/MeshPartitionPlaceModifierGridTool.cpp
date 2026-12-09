// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionPlaceModifierGridTool.h"

#include "InteractiveToolManager.h"

#include "BaseGizmos/TransformGizmoUtil.h"
#include "BaseGizmos/TransformProxy.h"

#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "Selection/ToolSelectionUtil.h"
#include "TargetInterfaces/MaterialProvider.h"
#include "TargetInterfaces/DynamicMeshProvider.h"
#include "ModelingToolTargetUtil.h"

#include "Modifiers/MeshPartitionProjectSculptLayersModifier.h"

#include "MeshPartitionCluster.h"
#include "MeshPartitionModifierActor.h"
#include "MeshPartitionEditorComponent.h"

#include "Mechanics/DragAlignmentMechanic.h"

#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionModelingToolsetModule.h" // LogMegaMeshModelingToolset
#include "ModelingObjectsCreationAPI.h"

#include "Engine/World.h"

#include "SceneManagement.h" // FPrimitiveDrawInterface

#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPartitionPlaceModifierGridTool)

#define LOCTEXT_NAMESPACE "UPlaceModifierGridTool"

using namespace UE::Geometry;

namespace PlaceModifierGridToolHelpers
{

struct FGridAxisResult
{
	int32 Count = 1;
	bool bUniformSpacing = true;
};

// Count unique positions by sorting and clustering with a tolerance.
// Also checks that unique positions are uniformly spaced.
FGridAxisResult AnalyzeGridAxis(TArray<double>& Positions)
{
	FGridAxisResult Result;
	if (Positions.IsEmpty())
	{
		return Result;
	}

	Positions.Sort();

	constexpr double Tolerance = 10.0; // 10 cm absolute tolerance

	// Collect unique positions
	TArray<double> UniquePositions;
	UniquePositions.Add(Positions[0]);
	for (int32 PositionIndex = 1; PositionIndex < Positions.Num(); ++PositionIndex)
	{
		if (Positions[PositionIndex] - UniquePositions.Last() > Tolerance)
		{
			UniquePositions.Add(Positions[PositionIndex]);
		}
	}

	Result.Count = UniquePositions.Num();

	// Check uniform spacing between consecutive unique positions
	if (UniquePositions.Num() >= 3)
	{
		const double ExpectedSpacing = (UniquePositions.Last() - UniquePositions[0]) / (UniquePositions.Num() - 1);
		for (int32 UniqueIndex = 1; UniqueIndex < UniquePositions.Num(); ++UniqueIndex)
		{
			const double ActualSpacing = UniquePositions[UniqueIndex] - UniquePositions[UniqueIndex - 1];
			if (FMath::Abs(ActualSpacing - ExpectedSpacing) > Tolerance)
			{
				Result.bUniformSpacing = false;
				break;
			}
		}
	}

	return Result;
}

} // anonymous namespace

namespace UE::MeshPartition
{

// -------------------------------------------------------------------------------------------------------------------------
// Builder
// -------------------------------------------------------------------------------------------------------------------------

USingleSelectionMeshEditingTool* UPlaceModifierGridToolBuilder::CreateNewTool(const FToolBuilderState& SceneState) const
{
	return NewObject<UPlaceModifierGridTool>(SceneState.ToolManager);
}

const FToolTargetTypeRequirements& UPlaceModifierGridToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements({
		UMaterialProvider::StaticClass(),
		UDynamicMeshProvider::StaticClass(),
		UPrimitiveComponentBackedTarget::StaticClass(),
	});

	return TypeRequirements;
}

// -------------------------------------------------------------------------------------------------------------------------
// Properties
// -------------------------------------------------------------------------------------------------------------------------

TArray<FName> UPlaceModifierGridToolProperties::GetDefinitionPriorityLayers() const
{
	if (TargetMeshPartition.IsValid())
	{
		if (const UMeshPartitionDefinition* const Definition = TargetMeshPartition->GetMeshPartitionDefinition())
		{
			return TArray<FName>(Definition->GetModifierTypePriorities());
		}
	}

	return TArray<FName>();
}

void UPlaceModifierGridToolProperties::MatchMeshPartitionLayout()
{
	using namespace PlaceModifierGridToolHelpers;

	bCanMatchLayout = EvaluateCanMatchLayout();
	if (!bCanMatchLayout)
	{
		if (!bSuppressMatchLayoutWarning)
		{
			FNotificationInfo Info(LOCTEXT("MatchLayoutFailed", "No grid layout found on the selected Mesh Partition."));
			Info.ExpireDuration = 3.0f;
			FSlateNotificationManager::Get().AddNotification(Info);
		}
		return;
	}

	const UMeshPartitionEditorComponent* const EditorComponent = Cast<UMeshPartitionEditorComponent>(TargetMeshPartition->GetMeshPartitionComponent());

	const TArray<UModifierComponent*> BaseModifiers = EditorComponent->GetModifiersFiltered(
		[](const UModifierComponent* const Modifier)
		{
			return Modifier->IsBase();
		});

	FBox CombinedBounds(ForceInit);
	TArray<double> XPositions;
	TArray<double> YPositions;

	for (const UModifierComponent* const BaseModifier : BaseModifiers)
	{
		const FVector Position = BaseModifier->GetComponentLocation();
		XPositions.Add(Position.X);
		YPositions.Add(Position.Y);

		const FBox ModifierBounds = BaseModifier->ComputeCombinedBounds();
		if (ModifierBounds.IsValid)
		{
			CombinedBounds += ModifierBounds;
		}
	}

	const FGridAxisResult XResult = AnalyzeGridAxis(XPositions);
	const FGridAxisResult YResult = AnalyzeGridAxis(YPositions);

	const FVector BoundsSize = CombinedBounds.GetSize();
	GridSize = FVector(BoundsSize.X, BoundsSize.Y, GridSize.Z);
	GridResolution = FInt32Point(XResult.Count, YResult.Count);

	// Reposition the gizmo to the center of the base modifiers
	if (OnMatchLayoutApplied)
	{
		OnMatchLayoutApplied(CombinedBounds.GetCenter());
	}
}

bool UPlaceModifierGridToolProperties::EvaluateCanMatchLayout() const
{
	using namespace PlaceModifierGridToolHelpers;

	if (!TargetMeshPartition.IsValid())
	{
		return false;
	}

	const UMeshPartitionEditorComponent* const EditorComponent = Cast<UMeshPartitionEditorComponent>(TargetMeshPartition->GetMeshPartitionComponent());
	if (!EditorComponent)
	{
		return false;
	}

	const TArray<UModifierComponent*> BaseModifiers = EditorComponent->GetModifiersFiltered(
		[](const UModifierComponent* const Modifier)
		{
			return Modifier->IsBase();
		});

	if (BaseModifiers.IsEmpty())
	{
		return false;
	}

	TArray<double> XPositions;
	TArray<double> YPositions;

	for (const UModifierComponent* const BaseModifier : BaseModifiers)
	{
		const FVector Position = BaseModifier->GetComponentLocation();
		XPositions.Add(Position.X);
		YPositions.Add(Position.Y);
	}

	const FGridAxisResult XResult = AnalyzeGridAxis(XPositions);
	const FGridAxisResult YResult = AnalyzeGridAxis(YPositions);

	const bool bIsCompleteGrid = (XResult.Count * YResult.Count == BaseModifiers.Num());
	return bIsCompleteGrid && XResult.bUniformSpacing && YResult.bUniformSpacing;
}

// -------------------------------------------------------------------------------------------------------------------------
// Tool
// -------------------------------------------------------------------------------------------------------------------------

UPlaceModifierGridTool::UPlaceModifierGridTool()
{
}

void UPlaceModifierGridTool::Setup()
{
	Super::Setup();

	AActor* const TargetActor = UE::ToolTarget::GetTargetActor(Target);
	AMeshPartition* MeshPartition = Cast<AMeshPartition>(TargetActor);
	if (!MeshPartition)
	{
		MeshPartition = Cast<AMeshPartition>(TargetActor->GetAttachParentActor());
	}
	TargetMeshPartition = MeshPartition;

	Settings = NewObject<UPlaceModifierGridToolProperties>(this);
	Settings->SetTargetMeshPartition(MeshPartition);
	AddToolPropertySource(Settings);
	Settings->RestoreProperties(this);

	UTransformProxy* const TransformProxy = NewObject<UTransformProxy>(this);

	Gizmo = UE::TransformGizmoUtil::CreateCustomRepositionableTransformGizmo(GetToolManager(),
		ETransformGizmoSubElements::TranslateAllAxes | ETransformGizmoSubElements::FreeTranslate
		| ETransformGizmoSubElements::RotateAllAxes, this);
	Gizmo->SetActiveTarget(TransformProxy, GetToolManager());
	Gizmo->ReinitializeGizmoTransform(TargetActor->GetActorTransform());

	DragAlignmentMechanic = NewObject<UDragAlignmentMechanic>(this);
	DragAlignmentMechanic->Setup(this);
	DragAlignmentMechanic->AddToGizmo(Gizmo);

	// Allow MatchMeshPartitionLayout to reposition the gizmo and reset rotation
	Settings->OnMatchLayoutApplied = [this](const FVector& NewCenter)
	{
		const FTransform NewTransform(NewCenter);
		Gizmo->ReinitializeGizmoTransform(NewTransform);
	};

	// Start with the grid matching the existing base modifier layout (if any)
	Settings->bSuppressMatchLayoutWarning = true;
	Settings->MatchMeshPartitionLayout();
	Settings->bSuppressMatchLayoutWarning = false;
}

void UPlaceModifierGridTool::Shutdown(EToolShutdownType InShutdownType)
{
	if (InShutdownType == EToolShutdownType::Accept)
	{
		GetToolManager()->BeginUndoTransaction(LOCTEXT("PlaceModifierGrid", "Place Modifier Grid"));

		const FTransform GridTransform = Gizmo->GetGizmoTransform();
		const FVector& TotalSize = Settings->GridSize;
		const FInt32Point& Resolution = Settings->GridResolution;
		const FName LayerName(Settings->PriorityLayer);
		const double SubPriority = Settings->SubPriority;

		const int32 CountX = FMath::Max(1, Resolution.X);
		const int32 CountY = FMath::Max(1, Resolution.Y);

		const double CellSizeX = TotalSize.X / CountX;
		const double CellSizeY = TotalSize.Y / CountY;
		const double HalfHeight = TotalSize.Z * 0.5;

		// Grid is centered on the gizmo position
		const double GridStartX = -TotalSize.X * 0.5;
		const double GridStartY = -TotalSize.Y * 0.5;

		UWorld* const World = GetToolManager()->GetWorld();
		AMeshPartition* const MeshPartition = TargetMeshPartition.Get();

		UMeshPartitionEditorComponent* const EditorComponent = MeshPartition
			? Cast<UMeshPartitionEditorComponent>(MeshPartition->GetMeshPartitionComponent())
			: nullptr;

		// Optionally give the grid a cluster, which then holds the shared priority layer and sub-priority for every cell.
		// One cell gets no cluster: there is nothing to share settings with.
		AMeshPartitionCluster* Cluster = nullptr;
		if (Settings->bCreateAsCluster && MeshPartition && CountX * CountY > 1)
		{
			// Cells are created in the world's current level, and a cluster must live in its members' level
			ULevel* const CellsLevel = World ? World->GetCurrentLevel() : nullptr;
			if (CellsLevel)
			{
				Cluster = AMeshPartitionCluster::Spawn(*CellsLevel, GridTransform.GetLocation(), TEXT("MC_ModifierGrid"), LayerName, SubPriority, MeshPartition);
			}

			if (Cluster == nullptr)
			{
				UE_LOGF(LogMegaMeshModelingToolset, Warning,
					"UPlaceModifierGridTool: could not create a cluster for the grid; its modifiers each keep their own priority layer.");
			}
		}

		// Optionally create a parent actor to group modifiers under; a cluster takes that role when there is one
		AActor* GroupParentActor = Settings->bGroupUnderParentActor ? Cluster : nullptr;
		if (Settings->bGroupUnderParentActor && !Cluster && MeshPartition)
		{
			FCreateActorParams ParentParams;
			ParentParams.TargetWorld = World;
			ParentParams.BaseName = TEXT("ModifierGrid");
			ParentParams.Transform = GridTransform;
			const FCreateActorResult ParentResult = UE::Modeling::CreateNewActor(GetToolManager(), MoveTemp(ParentParams));
			GroupParentActor = ParentResult.NewActor;
			if (GroupParentActor)
			{
				GroupParentActor->SetActorLabel(TEXT("ModifierGrid"));
				GroupParentActor->AttachToActor(MeshPartition, FAttachmentTransformRules::KeepWorldTransform);
			}
		}

		AActor* LastCreatedActor = nullptr;
		int32 NumClusterMembers = 0;

		// Create the modifier actor
		AModifierActor* const TemplateActor = NewObject<AModifierActor>(this);

		for (int32 CellY = 0; CellY < CountY; ++CellY)
		{
			for (int32 CellX = 0; CellX < CountX; ++CellX)
			{
				// Compute cell center in grid-local space
				const double LocalX = GridStartX + (CellX + 0.5) * CellSizeX;
				const double LocalY = GridStartY + (CellY + 0.5) * CellSizeY;
				const FVector LocalOffset(LocalX, LocalY, 0.0);

				const FTransform CellTransform(GridTransform.GetRotation(), GridTransform.TransformPosition(LocalOffset), GridTransform.GetScale3D());

				FCreateActorParams CreateActorParams;
				CreateActorParams.TargetWorld = World;
				CreateActorParams.BaseName = TEXT("ProjectMeshLayersModifier");
				CreateActorParams.Transform = CellTransform;
				CreateActorParams.TemplateAsset = TemplateActor;
				const FCreateActorResult CreateActorResult = UE::Modeling::CreateNewActor(GetToolManager(), MoveTemp(CreateActorParams));
				AModifierActor* const NewActor = StaticCast<AModifierActor*>(CreateActorResult.NewActor);

				if (NewActor == nullptr)
				{
					continue;
				}

				// Create the modifier component
				FCreateComponentParams Params;
				Params.HostActor = NewActor;
				Params.BaseName = "";
				Params.bSetAsRoot = false;
				Params.bTransact = true;
				Params.ComponentClass = UProjectMeshLayersModifier::StaticClass();

				const FCreateComponentResult CreateComponentResult = UE::Modeling::CreateNewComponentOnActor(GetToolManager(), MoveTemp(Params));
				UModifierComponent* const ModifierComponent = StaticCast<UModifierComponent*>(CreateComponentResult.NewComponent);

				if (ModifierComponent && MeshPartition)
				{
					ModifierComponent->Modify(true);
					ModifierComponent->SetAffectedMeshPartition(MeshPartition);

					if (!LayerName.IsNone())
					{
						ModifierComponent->SetPriorityLayer(LayerName);
					}

					// The cluster carries the grid's sub-priority, which frees each cell's own priority to order it within the cluster
					if (Cluster)
					{
						ModifierComponent->SetCluster(Cluster);
						ModifierComponent->SetPriority(static_cast<double>(CellY * CountX + CellX));
						++NumClusterMembers;
					}
					else
					{
						ModifierComponent->SetPriority(SubPriority);
					}

					// Set edit extents of both projection methods to cover the cell volume (extents are half-sizes)
					if (UProjectMeshLayersModifier* const SculptLayersModifier = Cast<UProjectMeshLayersModifier>(ModifierComponent))
					{
						SculptLayersModifier->SetEditExtents(FVector2d(CellSizeX * 0.5, CellSizeY * 0.5));
						SculptLayersModifier->SetVerticalExtents(HalfHeight, HalfHeight);
						SculptLayersModifier->SetEditVolumeExtents(FVector3d(CellSizeX * 0.5, CellSizeY * 0.5, HalfHeight));
					}

					ModifierComponent->PostEditChange();

					if (EditorComponent)
					{
						EditorComponent->OnModifierAssigned();
					}

					// Attach to the group parent or the MeshPartition actor so it nests in the outliner
					AActor* const AttachTarget = GroupParentActor ? GroupParentActor : MeshPartition;
					NewActor->AttachToActor(AttachTarget, FAttachmentTransformRules::KeepWorldTransform);
				}

				NewActor->Modifier = ModifierComponent;
				LastCreatedActor = NewActor;
			}
		}

		// Do not leave a cluster behind when no cell reached it
		if (Cluster != nullptr && NumClusterMembers == 0)
		{
			World->DestroyActor(Cluster);
		}

		if (LastCreatedActor != nullptr)
		{
			ToolSelectionUtil::SetNewActorSelection(GetToolManager(), LastCreatedActor);
		}

		GetToolManager()->EndUndoTransaction();
	}

	Settings->SaveProperties(this);
	Settings->OnMatchLayoutApplied = nullptr;
	Settings = nullptr;

	DragAlignmentMechanic->Shutdown();
	DragAlignmentMechanic = nullptr;

	GetToolManager()->GetPairedGizmoManager()->DestroyAllGizmosByOwner(this);
	Gizmo = nullptr;

	Super::Shutdown(InShutdownType);
}

void UPlaceModifierGridTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	DragAlignmentMechanic->Render(RenderAPI);
	RenderGrid(RenderAPI);
}

void UPlaceModifierGridTool::RenderGrid(IToolsContextRenderAPI* RenderAPI) const
{
	if (!RenderAPI || !Settings)
	{
		return;
	}

	FPrimitiveDrawInterface* const PDI = RenderAPI->GetPrimitiveDrawInterface();
	if (!PDI)
	{
		return;
	}

	const FTransform GridTransform = Gizmo->GetGizmoTransform();
	const FVector& TotalSize = Settings->GridSize;
	const FInt32Point& Resolution = Settings->GridResolution;

	const int32 CountX = FMath::Max(1, Resolution.X);
	const int32 CountY = FMath::Max(1, Resolution.Y);

	const double HalfSizeX = TotalSize.X * 0.5;
	const double HalfSizeY = TotalSize.Y * 0.5;
	const double HalfSizeZ = TotalSize.Z * 0.5;

	// Draw grid lines at both the top and bottom Z planes
	for (const double LocalZ : {HalfSizeZ, -HalfSizeZ})
	{
		// Lines along Y
		for (int32 LineIndex = 0; LineIndex <= CountX; ++LineIndex)
		{
			const double LocalX = -HalfSizeX + LineIndex * (TotalSize.X / CountX); //-V609
			const FVector Start = GridTransform.TransformPosition(FVector(LocalX, -HalfSizeY, LocalZ));
			const FVector End = GridTransform.TransformPosition(FVector(LocalX, HalfSizeY, LocalZ));
			PDI->DrawLine(Start, End, FLinearColor::Yellow, SDPG_World);
		}

		// Lines along X
		for (int32 LineIndex = 0; LineIndex <= CountY; ++LineIndex)
		{
			const double LocalY = -HalfSizeY + LineIndex * (TotalSize.Y / CountY); //-V609
			const FVector Start = GridTransform.TransformPosition(FVector(-HalfSizeX, LocalY, LocalZ));
			const FVector End = GridTransform.TransformPosition(FVector(HalfSizeX, LocalY, LocalZ));
			PDI->DrawLine(Start, End, FLinearColor::Yellow, SDPG_World);
		}
	}

	// Draw vertical edges connecting the top and bottom planes at each grid intersection
	for (int32 LineIndexX = 0; LineIndexX <= CountX; ++LineIndexX)
	{
		const double LocalX = -HalfSizeX + LineIndexX * (TotalSize.X / CountX); //-V609
		for (int32 LineIndexY = 0; LineIndexY <= CountY; ++LineIndexY)
		{
			const double LocalY = -HalfSizeY + LineIndexY * (TotalSize.Y / CountY); //-V609
			const FVector Start = GridTransform.TransformPosition(FVector(LocalX, LocalY, -HalfSizeZ));
			const FVector End = GridTransform.TransformPosition(FVector(LocalX, LocalY, HalfSizeZ));
			PDI->DrawLine(Start, End, FLinearColor::Yellow, SDPG_World);
		}
	}
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
