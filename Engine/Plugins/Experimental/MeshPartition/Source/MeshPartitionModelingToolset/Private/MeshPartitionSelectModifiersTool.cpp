// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionSelectModifiersTool.h"

#include "Algo/AnyOf.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "BaseBehaviors/MouseWheelBehavior.h"
#include "InputState.h" // FInputDeviceState
#include "InteractiveToolManager.h"
#include "ToolSceneQueriesUtil.h"
#include "ToolContextInterfaces.h"

#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModifierComponent.h"
#include "Modifiers/MeshPartitionEditableModifierBase.h"

#include "Editor.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "ScopedTransaction.h"
#include "Selection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPartitionSelectModifiersTool)

#define LOCTEXT_NAMESPACE "USelectModifiersTool"

namespace UE::MeshPartition
{

namespace MeshPartitionSelectModifiersToolLocals
{
	/** Reserved SelectionLayer entry targeting the base mesh providers, which belong to no stack layer of their own. */
	const FName BaseProviderLayerOption(TEXT("<Base Provider>"));

	/** The target definition's first modifier layer, or the base-provider entry when it declares none. */
	FName GetFirstDefinitionLayer(const USelectModifiersToolProperties& InProperties)
	{
		if (InProperties.TargetMeshPartition)
		{
			if (const UMeshPartitionDefinition* Definition = InProperties.TargetMeshPartition->GetMeshPartitionDefinition())
			{
				const TArray<FName>& Priorities = Definition->GetModifierTypePriorities();

				if (!Priorities.IsEmpty())
				{
					return Priorities[0];
				}
			}
		}

		return BaseProviderLayerOption;
	}

	/** Selection test of one of a modifier's (axis-aligned) bounds against the active selection shape. InQueryBounds is
	    the shape's enclosing AABB, which is the whole test for Box. */
	bool ShapeIntersectsBounds(const FVector& InCenter, const USelectModifiersToolProperties& InProperties, const FBox& InQueryBounds, const FBox& InModifierBounds)
	{
		switch (InProperties.SelectionShape)
		{
		case EMeshPartitionSelectionShape::Sphere:
			return FMath::SphereAABBIntersection(InCenter, InProperties.Radius * InProperties.Radius, InModifierBounds);

		case EMeshPartitionSelectionShape::Cylinder:
		{
			// Cylinder is Z-axis aligned: require a Z-range overlap, then test the box's closest XY point to the axis.
			const double HalfHeight = InProperties.CylinderHeight * 0.5;

			if ((InModifierBounds.Min.Z > (InCenter.Z + HalfHeight)) || (InModifierBounds.Max.Z < (InCenter.Z - HalfHeight)))
			{
				return false;
			}

			const double ClosestX = FMath::Clamp(InCenter.X, InModifierBounds.Min.X, InModifierBounds.Max.X);
			const double ClosestY = FMath::Clamp(InCenter.Y, InModifierBounds.Min.Y, InModifierBounds.Max.Y);
			const double DeltaX = ClosestX - InCenter.X;
			const double DeltaY = ClosestY - InCenter.Y;
			const double RadiusSquared = InProperties.Radius * InProperties.Radius;
			
			return ((DeltaX * DeltaX) + (DeltaY * DeltaY)) <= RadiusSquared;
		}
		case EMeshPartitionSelectionShape::Box:
		default:
			return InModifierBounds.Intersect(InQueryBounds);
		}
	}

	bool ShapeIntersectsModifier(const FVector& InCenter, const USelectModifiersToolProperties& InProperties, const FBox& InQueryBounds, const MeshPartition::UModifierComponent& InModifier)
	{
		auto IntersectsBounds = [&InCenter, &InProperties, &InQueryBounds](const FBox& InModifierBounds)
		{
			return ShapeIntersectsBounds(InCenter, InProperties, InQueryBounds, InModifierBounds);
		};

		if (const MeshPartition::UEditableModifierBase* EditableModifier = Cast<const MeshPartition::UEditableModifierBase>(&InModifier))
		{
			// Every selection shape is world-axis-aligned, so a rotated edit volume is tested by its world AABB.
			return Algo::AnyOf(EditableModifier->GetBoundsForEdit(), [&IntersectsBounds](const Geometry::FOrientedBox3d& InEditBox)
			{
				return IntersectsBounds(FBox(InEditBox));
			});
		}

		return Algo::AnyOf(InModifier.ComputeBounds(), IntersectsBounds);
	}
}

// -------------------------------------------------------------------------------------------------------------------------
// USelectModifiersToolProperties

TArray<FName> USelectModifiersToolProperties::GetLayerOptions() const
{
	TArray<FName> Options;

	// The base mesh providers report no layer either, so they need a dedicated entry to be distinguishable from "None".
	Options.AddUnique(MeshPartitionSelectModifiersToolLocals::BaseProviderLayerOption);

	if (TargetMeshPartition)
	{
		if (const UMeshPartitionDefinition* Definition = TargetMeshPartition->GetMeshPartitionDefinition())
		{
			Options.Append(Definition->GetModifierTypePriorities());
		}
	}

	// Always offer "None" so modifiers with no proper layer assigned (GetType() == NAME_None) can be selected.
	Options.AddUnique(NAME_None);

	return Options;
}

// -------------------------------------------------------------------------------------------------------------------------
// USelectModifiersToolBuilder

bool USelectModifiersToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	return true;
}

UInteractiveTool* USelectModifiersToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	USelectModifiersTool* NewTool = NewObject<USelectModifiersTool>(InSceneState.ToolManager);
	NewTool->SetWorld(InSceneState.World);
	return NewTool;
}

// -------------------------------------------------------------------------------------------------------------------------
// USelectModifiersTool

void USelectModifiersTool::SetWorld(UWorld* InWorld)
{
	World = InWorld;
}

void USelectModifiersTool::Setup()
{
	USingleClickTool::Setup();

	SetToolDisplayName(LOCTEXT("ToolName", "Select Modifiers"));

	UMouseHoverBehavior* HoverBehavior = NewObject<UMouseHoverBehavior>(this);
	HoverBehavior->Initialize(this);
	AddInputBehavior(HoverBehavior);

	// Gate capture to shift so unmodified wheel is left to the viewport (camera zoom).
	UMouseWheelInputBehavior* WheelBehavior = NewObject<UMouseWheelInputBehavior>(this);
	WheelBehavior->Initialize(this);
	WheelBehavior->ModifierCheckFunc = [](const FInputDeviceState& InInput) { return InInput.bShiftKeyDown; };
	AddInputBehavior(WheelBehavior);

	Properties = NewObject<USelectModifiersToolProperties>(this);
	AddToolPropertySource(Properties);
	Properties->RestoreProperties(this);

	SelectionMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/MeshPartition/Materials/M_Selection.M_Selection"));

	InitializeDefaultTarget();

	GetToolManager()->DisplayMessage(LOCTEXT("ToolMessage", "Move the cursor to position the selection shape, then click to select the modifiers of the chosen layer inside it. Shift + Mouse Wheel resizes the volume."),
									 EToolMessageLevel::UserNotification);
}

void USelectModifiersTool::Shutdown(EToolShutdownType InShutdownType)
{
	// Persist so the next activation reuses the last layer/shape/size (RestoreProperties in Setup reads this back).
	if (Properties)
	{
		Properties->SaveProperties(this);
	}

	USingleClickTool::Shutdown(InShutdownType);
}

void USelectModifiersTool::InitializeDefaultTarget()
{
	if (!World || !Properties)
	{
		return;
	}

	// The target isn't persisted across activations (TransientToolProperty), so this normally runs every time.
	if (!Properties->TargetMeshPartition)
	{
		for (TActorIterator<MeshPartition::AMeshPartition> ActorIt(World); ActorIt; ++ActorIt)
		{
			Properties->TargetMeshPartition = *ActorIt;
			break;
		}
	}

	// Default to the definition's first layer. Also covers a restored layer the current target no longer declares.
	const TArray<FName> Layers = Properties->GetLayerOptions();

	if (Properties->SelectionLayer.IsNone() || !Layers.Contains(Properties->SelectionLayer))
	{
		Properties->SelectionLayer = MeshPartitionSelectModifiersToolLocals::GetFirstDefinitionLayer(*Properties);
	}
}

FBox USelectModifiersTool::GetQueryBounds() const
{
	if (!Properties)
	{
		return FBox(CurrentBoxCenter, CurrentBoxCenter);
	}

	switch (Properties->SelectionShape)
	{
	case EMeshPartitionSelectionShape::Sphere:
	{
		const FVector Extents(Properties->Radius);
		return FBox(CurrentBoxCenter - Extents, CurrentBoxCenter + Extents);
	}
	case EMeshPartitionSelectionShape::Cylinder:
	{
		const FVector Extents(Properties->Radius, Properties->Radius, Properties->CylinderHeight * 0.5);
		return FBox(CurrentBoxCenter - Extents, CurrentBoxCenter + Extents);
	}
	case EMeshPartitionSelectionShape::Box:
	default:
	{
		const FVector HalfSize = Properties->BoxSize * 0.5;
		return FBox(CurrentBoxCenter - HalfSize, CurrentBoxCenter + HalfSize);
	}
	}
}

void USelectModifiersTool::UpdateBoxCenter(const FInputDeviceRay& InDevicePos)
{
	const FRay WorldRay = InDevicePos.WorldRay;

	FHitResult Hit;
	
	if (ToolSceneQueriesUtil::FindNearestVisibleObjectHit(this, Hit, WorldRay))
	{
		CurrentBoxCenter = Hit.ImpactPoint;
		bHasValidPosition = true;
		return;
	}

	// Fall back to the Z=0 ground plane when nothing in the scene is hit.
	const double IntersectParam = FMath::RayPlaneIntersectionParam(WorldRay.Origin, WorldRay.Direction, FPlane(FVector::ZeroVector, FVector::UpVector));
	
	if ((IntersectParam > 0.0) && FMath::IsFinite(IntersectParam))
	{
		CurrentBoxCenter = WorldRay.Origin + WorldRay.Direction * IntersectParam;
		bHasValidPosition = true;
	}
	else
	{
		bHasValidPosition = false;
	}
}

void USelectModifiersTool::SelectModifiersInShape()
{
	if (!Properties || !Properties->TargetMeshPartition || !GEditor)
	{
		return;
	}

	UMeshPartitionEditorComponent* EditorComponent = Cast<UMeshPartitionEditorComponent>(Properties->TargetMeshPartition->GetMeshPartitionComponent());

	if (!EditorComponent)
	{
		GetToolManager()->DisplayMessage(LOCTEXT("NoEditorComponent", "The target Mesh Partition has no editor component to query."),
										 EToolMessageLevel::UserWarning);
		return;
	}

	const FBox QueryBounds = GetQueryBounds();
	const FName SelectedLayer = Properties->SelectionLayer;
	const bool bSelectBaseProviders = (SelectedLayer == MeshPartitionSelectModifiersToolLocals::BaseProviderLayerOption);
	const TArray<MeshPartition::UModifierComponent*> ModifierCandidates = EditorComponent->GetModifiersFiltered(
		[bSelectBaseProviders, SelectedLayer](const MeshPartition::UModifierComponent* InModifier)
		{
			return InModifier->IsRegistered()
				&& (bSelectBaseProviders ? InModifier->IsBase() : (!InModifier->IsBase() && (InModifier->GetType() == SelectedLayer)));
		});

	const FScopedTransaction Transaction(LOCTEXT("SelectModifiersTransaction", "Select Modifiers"));

	USelection* const ActorSelection = GEditor->GetSelectedActors();
	// Don't show modifier bounds when used in the select -> sculpt workflow to avoid unnecessary noise.
	const bool bShowSelectedModifierBounds = NextToolIdentifier.IsEmpty() && (ActorSelection != nullptr);

	if (bShowSelectedModifierBounds)
	{
		ActorSelection->BeginBatchSelectOperation();
	}

	constexpr bool bNoteSelectionChange = false;
	constexpr bool bDeselectBSPSurfs = true;
	GEditor->SelectNone(bNoteSelectionChange, bDeselectBSPSurfs);

	TArray<MeshPartition::UModifierComponent*> SelectedModifiers;

	for (MeshPartition::UModifierComponent* Modifier : ModifierCandidates)
	{
		if (!MeshPartitionSelectModifiersToolLocals::ShapeIntersectsModifier(CurrentBoxCenter, *Properties, QueryBounds, *Modifier))
		{
			continue;
		}

		constexpr bool bSelected = true;
		constexpr bool bNotify = false;

		if (AActor* Owner = Modifier->GetOwner())
		{
			GEditor->SelectActor(Owner, bSelected, bNotify);
		}

		GEditor->SelectComponent(Modifier, bSelected, bNotify);
		SelectedModifiers.Add(Modifier);
	}

	if (bShowSelectedModifierBounds)
	{
		constexpr bool bNotifyBatchEnd = false;
		ActorSelection->EndBatchSelectOperation(bNotifyBatchEnd);
	}

	GEditor->NoteSelectionChange();

	if (bShowSelectedModifierBounds)
	{
		if (UTypedElementSelectionSet* const SelectionSet = ActorSelection->GetElementSelectionSet())
		{
			SelectionSet->NotifyPendingChanges();
		}
	}

	const FText SelectionTarget = bSelectBaseProviders
		? LOCTEXT("BaseProviderSelectionTarget", "the base providers")
		: FText::Format(LOCTEXT("LayerSelectionTarget", "layer '{0}'"), FText::FromName(SelectedLayer));

	GetToolManager()->DisplayMessage(FText::Format(LOCTEXT("SelectionResult", "Selected {0} modifier(s) of {1}."), SelectedModifiers.Num(), SelectionTarget),
									 EToolMessageLevel::UserNotification);

	// "Select-then-edit" flow: end the tool once something was selected. A request rather than an immediate EndTool,
	//  so shutdown happens after this input is processed. A click that selected nothing leaves the tool active.
	if (!NextToolIdentifier.IsEmpty() && !SelectedModifiers.IsEmpty())
	{
		GetToolManager()->PostActiveToolShutdownRequest(this, EToolShutdownType::Completed);
	}
}

void USelectModifiersTool::Render(IToolsContextRenderAPI* InRenderAPI)
{
	if (!bHasValidPosition || !InRenderAPI || !Properties)
	{
		return;
	}

	FPrimitiveDrawInterface* PDI = InRenderAPI->GetPrimitiveDrawInterface();

	if (!PDI)
	{
		return;
	}

	// Render the selection volume as a solid (material-shaded) shape. Falls back to wireframe if the material is missing.
	const FMaterialRenderProxy* MaterialProxy = SelectionMaterial ? SelectionMaterial->GetRenderProxy() : nullptr;

	if (!MaterialProxy)
	{
		constexpr float LineThickness = 5.0f;
		constexpr float DepthBias = 0.0f;
		constexpr bool bScreenSpace = true;

		switch (Properties->SelectionShape)
		{
		case EMeshPartitionSelectionShape::Sphere:
			DrawWireSphereAutoSides(PDI, CurrentBoxCenter, FLinearColor::Green, Properties->Radius, SDPG_World, LineThickness, DepthBias, bScreenSpace);
			break;
		case EMeshPartitionSelectionShape::Cylinder:
		{
			constexpr int32 NumSides = 16;
			DrawWireCylinder(PDI, CurrentBoxCenter, FVector::ForwardVector, FVector::RightVector, FVector::UpVector,
							 FLinearColor::Green, Properties->Radius, Properties->CylinderHeight * 0.5, NumSides, SDPG_World, LineThickness, DepthBias, bScreenSpace);
			break;
		}
		case EMeshPartitionSelectionShape::Box:
		default:
			DrawWireBox(PDI, GetQueryBounds(), FLinearColor::Green, SDPG_World, LineThickness, DepthBias, bScreenSpace);
			break;
		}

		return;
	}

	switch (Properties->SelectionShape)
	{
	case EMeshPartitionSelectionShape::Sphere:
	{
		constexpr int32 NumSides = 24;
		constexpr int32 NumRings = 12;
		DrawSphere(PDI, CurrentBoxCenter, FRotator::ZeroRotator, FVector(Properties->Radius), NumSides, NumRings, MaterialProxy, SDPG_World);
		break;
	}
	case EMeshPartitionSelectionShape::Cylinder:
	{
		constexpr uint32 NumSides = 24;
		DrawCylinder(PDI, CurrentBoxCenter, FVector::ForwardVector, FVector::RightVector, FVector::UpVector,
					 Properties->Radius, Properties->CylinderHeight * 0.5, NumSides, MaterialProxy, SDPG_World);
		break;
	}
	case EMeshPartitionSelectionShape::Box:
	default:
	{
		const FMatrix BoxToWorld = FTranslationMatrix(CurrentBoxCenter);
		const FVector Radii = Properties->BoxSize * 0.5;
		DrawBox(PDI, BoxToWorld, Radii, MaterialProxy, SDPG_World);
		break;
	}
	}
}

FInputRayHit USelectModifiersTool::IsHitByClick(const FInputDeviceRay& InClickPos)
{
	FInputRayHit Result;
	Result.bHit = true;
	return Result;
}

void USelectModifiersTool::OnClicked(const FInputDeviceRay& InClickPos)
{
	UpdateBoxCenter(InClickPos);
	
	if (bHasValidPosition)
	{
		SelectModifiersInShape();
	}
}

FInputRayHit USelectModifiersTool::BeginHoverSequenceHitTest(const FInputDeviceRay& InPressPos)
{
	FInputRayHit Result;
	Result.bHit = true;
	return Result;
}

void USelectModifiersTool::OnBeginHover(const FInputDeviceRay& InDevicePos)
{
	UpdateBoxCenter(InDevicePos);
}

bool USelectModifiersTool::OnUpdateHover(const FInputDeviceRay& InDevicePos)
{
	UpdateBoxCenter(InDevicePos);
	return true;
}

void USelectModifiersTool::OnEndHover()
{
	// Keep the last box visible; nothing to clean up.
}

FInputRayHit USelectModifiersTool::ShouldRespondToMouseWheel(const FInputDeviceRay& InCurrentPos)
{
	// The shift gate is applied by the behavior's ModifierCheckFunc, so always accept here.
	FInputRayHit Result;
	Result.bHit = true;
	return Result;
}

void USelectModifiersTool::OnMouseWheelScrollUp(const FInputDeviceRay& InCurrentPos)
{
	constexpr bool bGrow = true;
	ApplyUniformResize(bGrow);
}

void USelectModifiersTool::OnMouseWheelScrollDown(const FInputDeviceRay& InCurrentPos)
{
	constexpr bool bGrow = false;
	ApplyUniformResize(bGrow);
}

void USelectModifiersTool::ApplyUniformResize(bool bInGrow)
{
	if (!Properties)
	{
		return;
	}

	constexpr double ResizeStep = 1.1;
	constexpr double MinSize = 1.0;
	const double Factor = bInGrow ? ResizeStep : (1.0 / ResizeStep);

	switch (Properties->SelectionShape)
	{
	case EMeshPartitionSelectionShape::Sphere:
		Properties->Radius = FMath::Max(Properties->Radius * Factor, MinSize);
		break;
	case EMeshPartitionSelectionShape::Cylinder:
		Properties->Radius = FMath::Max(Properties->Radius * Factor, MinSize);
		Properties->CylinderHeight = FMath::Max(Properties->CylinderHeight * Factor, MinSize);
		break;
	case EMeshPartitionSelectionShape::Box:
	default:
		Properties->BoxSize.X = FMath::Max(Properties->BoxSize.X * Factor, MinSize);
		Properties->BoxSize.Y = FMath::Max(Properties->BoxSize.Y * Factor, MinSize);
		Properties->BoxSize.Z = FMath::Max(Properties->BoxSize.Z * Factor, MinSize);
		break;
	}

	// Refresh the details panel so the size field reflects the new value live.
	NotifyOfPropertyChangeByTool(Properties);
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
