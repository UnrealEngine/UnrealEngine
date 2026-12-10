// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshTextureStrokeTool.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "IMeshPaintComponentAdapter.h"
#include "InteractiveToolManager.h"
#include "Internationalization/Text.h"
#include "MeshPaintSelection.h"
#include "MeshPaintNaniteFallbackOverride.h"
#include "MeshPaintSession.h"
#include "MeshPaintTargetBackend.h"
#include "MeshPaintVertexColorPropagation.h"
#include "ToolContextInterfaces.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshTextureStrokeTool)

#define LOCTEXT_NAMESPACE "MeshTextureStrokeTool"

/*
 * ToolBuilder
 */

bool UMeshTextureStrokeToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	UE::MeshPaintingToolset::FMeshPaintSelection const* MeshPaintSelection = UE::MeshPaintingToolset::FindSelection(SceneState.ToolManager);
	if (MeshPaintSelection == nullptr || !MeshPaintSelection->SupportsTextureColorPaint())
	{
		return false;
	}

	// A stroke on the CPU backend only shows when it ends, so the tool does not start without a registered backend.
	return UE::MeshPaintingCore::IsRegisteredBackendAvailable(EMeshPaintStrokeTarget::MeshPaintTexture);
}

UInteractiveTool* UMeshTextureStrokeToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	return NewObject<UMeshTextureStrokeTool>(SceneState.ToolManager);
}

/*
 * Tool
 */

UMeshTextureStrokeToolBase::UMeshTextureStrokeToolBase()
{
	PropertyClass = UMeshTextureStrokeToolProperties::StaticClass();
}

void UMeshTextureStrokeToolBase::Setup()
{
	Super::Setup();

	StrokeProperties = Cast<UMeshTextureStrokeToolProperties>(BrushProperties);
	NaniteFallbackOverride = MakePimpl<FMeshPaintNaniteFallbackOverride>();
}

void UMeshTextureStrokeToolBase::OnSessionReleased()
{
	// After the session, whose paint geometry was built from the Nanite duplicates.
	NaniteFallbackOverride.Reset();
}

bool UMeshTextureStrokeToolBase::TickTargets()
{
	// A rebuilt mesh gets a new duplicate, and new paint geometry in the same frame.
	return NaniteFallbackOverride.IsValid() && NaniteFallbackOverride->Tick();
}

void UMeshTextureStrokeToolBase::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);

	if (Property != nullptr && Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMeshTextureStrokeToolProperties, bUseFullDetailNaniteFallback))
	{
		// The next tick recaches the targets, which builds or releases the duplicates and drops the paint geometry.
		if (Selection != nullptr)
		{
			Selection->Refresh();
		}
	}
}

bool UMeshTextureStrokeToolBase::IsMeshAdapterSupported(TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter) const
{
	return MeshAdapter.IsValid() && MeshAdapter->SupportsTextureColorPaint();
}

void UMeshTextureStrokeToolBase::GetModifiedTexturesToSave(TArray<UObject*>& OutTexturesToSave) const
{
	// Every modified texture of the selection, as the first generation tool does. A list of what this tool painted would
	// be lost when the tool restarts, which happens whenever the palette tab is left and entered again.
	for (UMeshComponent const* Component : GetTargetComponents())
	{
		UTexture* Texture = Component->GetMeshPaintTexture();
		if (Texture != nullptr && Texture->GetOutermost()->IsDirty())
		{
			OutTexturesToSave.AddUnique(Texture);
		}
	}
}

void UMeshTextureStrokeToolBase::SwapColors()
{
	if (StrokeProperties == nullptr)
	{
		return;
	}

	StrokeProperties->Modify();
	Swap(StrokeProperties->PaintColor, StrokeProperties->EraseColor);
}

void UMeshTextureStrokeToolBase::OnStrokeStarting()
{
	if (StrokeProperties != nullptr && Session != nullptr)
	{
		Session->SetSeamGutterTexels(StrokeProperties->SeamGutter);
	}
}

TPimplPtr<FMeshPaintStroke> UMeshTextureStrokeToolBase::MakeStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, FText const& InDescription)
{
	return MakePimpl<FMeshPaintStroke>(InComponents, EMeshPaintStrokeTarget::MeshPaintTexture, InBrush, InDescription, Session);
}

FText UMeshTextureStrokeToolBase::GetStartMessage() const
{
	return LOCTEXT("OnStartTextureStrokeTool", "Paint colors to the Mesh Paint Texture object stored on mesh components. Hold Shift to paint the erase color.");
}

FText UMeshTextureStrokeToolBase::GetStrokeDescription() const
{
	return LOCTEXT("TextureStrokeTransaction", "Texture Paint");
}

FText UMeshTextureStrokeToolBase::GetFillDescription() const
{
	return LOCTEXT("FillTextureTransaction", "Fill Texture");
}

void UMeshTextureStrokeToolBase::OnTargetsRecaching(UE::MeshPaintingToolset::FMeshPaintSelection& InOutSelection)
{
	// Before any paint geometry is built, so that it is built from the duplicates.
	if (!NaniteFallbackOverride.IsValid())
	{
		return;
	}

	TArray<UStaticMesh*> StaticMeshes;
	if (StrokeProperties != nullptr && StrokeProperties->bUseFullDetailNaniteFallback)
	{
		for (UMeshComponent* MeshComponent : InOutSelection.GetSelectedComponents())
		{
			UStaticMeshComponent const* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent);
			if (StaticMeshComponent != nullptr && !StaticMeshComponent->HasAnyFlags(RF_Transient) && StaticMeshComponent->GetStaticMesh() != nullptr)
			{
				StaticMeshes.AddUnique(StaticMeshComponent->GetStaticMesh());
			}
		}
	}
	NaniteFallbackOverride->SetOverriddenMeshes(StaticMeshes);
}

FMeshPaintBrush UMeshTextureStrokeToolBase::MakeBrush() const
{
	FMeshPaintBrush Brush;
	Brush.Radius = BrushProperties->Radius;
	// The strength is the opacity of the stroke. It is not squared as the other paint tools do, because dabs don't add up.
	Brush.Strength = BrushProperties->Strength;
	Brush.Falloff = 1.0f - BrushProperties->Hardness;
	if (StrokeProperties != nullptr)
	{
		Brush.PaintColor = StrokeProperties->PaintColor;
		Brush.EraseColor = StrokeProperties->EraseColor;
		Brush.bWriteRed = StrokeProperties->bWriteRed;
		Brush.bWriteGreen = StrokeProperties->bWriteGreen;
		Brush.bWriteBlue = StrokeProperties->bWriteBlue;
		Brush.bWriteAlpha = StrokeProperties->bWriteAlpha;
		Brush.bOnlyFrontFacing = StrokeProperties->bOnlyFrontFacing;
		Brush.BackfaceAngle = StrokeProperties->BackfaceAngle;
		Brush.Flow = StrokeProperties->Flow;
		Brush.Alpha = StrokeProperties->Alpha;
		Brush.AlphaAngle = StrokeProperties->AlphaAngle;
	}
	return Brush;
}

float UMeshTextureStrokeToolBase::GetDabSpacingFraction() const
{
	return (StrokeProperties != nullptr) ? StrokeProperties->DabSpacing : Super::GetDabSpacingFraction();
}

bool UMeshTextureStrokeToolBase::IsAirbrushEnabled() const
{
	return StrokeProperties != nullptr && StrokeProperties->bAirbrush;
}

bool UMeshTextureStrokeToolBase::ShouldFollowPath() const
{
	return StrokeProperties != nullptr && StrokeProperties->bFollowPath;
}

void UMeshTextureStrokeToolBase::OnDabsApplied(TConstArrayView<FMeshPaintTraceHit> InHits)
{
	if (bNotifiedPaintWithoutPreview)
	{
		return;
	}

	UE::MeshPaintingToolset::FMeshPaintSelection const* MeshPaintSelection = Selection;
	if (MeshPaintSelection == nullptr)
	{
		return;
	}

	// Decided from what the cursor hit. Asking the stroke what it painted would read the texture back from the GPU.
	for (FMeshPaintTraceHit const& Hit : InHits)
	{
		UMeshComponent const* HitComponent = Hit.bHit ? Hit.Component.Get() : nullptr;
		const TSharedPtr<IMeshPaintComponentAdapter> Adapter = (HitComponent != nullptr) ? MeshPaintSelection->GetAdapterForComponent(HitComponent) : nullptr;
		// What the GPU can't paint, such as instanced meshes, is painted on the CPU, which has no preview.
		if (Adapter.IsValid() && !Adapter->SupportsGpuTexturePaint())
		{
			bNotifiedPaintWithoutPreview = true;
			GetToolManager()->DisplayMessage(
				LOCTEXT("PaintWithoutPreview", "Paint on instanced meshes appears when the stroke ends."),
				EToolMessageLevel::UserNotification);
			return;
		}
	}
}

/*
 * Mesh paint texture tool
 */

UMeshTextureStrokeTool::UMeshTextureStrokeTool()
{
	PropertyClass = UMeshTextureStrokeToolProperties::StaticClass();
}

void UMeshTextureStrokeTool::GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const
{
	OutVisualization.PaintMode = EMeshPaintVisualizePaintMode::TextureColor;
}

bool UMeshTextureStrokeTool::IsValidForSelection() const
{
	// Same conditions as the builder of the tool.
	UE::MeshPaintingToolset::FMeshPaintSelection const* MeshPaintSelection = Selection;
	return MeshPaintSelection != nullptr && MeshPaintSelection->SupportsTextureColorPaint() && UE::MeshPaintingCore::IsRegisteredBackendAvailable(EMeshPaintStrokeTarget::MeshPaintTexture);
}

FMeshPaintCommitAction UMeshTextureStrokeTool::MakeCommitAction() const
{
	if (StrokeProperties == nullptr || !StrokeProperties->bPropagateToVertexColor)
	{
		return nullptr;
	}
	// Materials on weaker platforms read vertex color where others read the mesh paint texture, so both stay in one undo step.
	return [](TConstArrayView<UMeshComponent*> InPaintedComponents)
	{
		for (UMeshComponent* Component : InPaintedComponents)
		{
			if (UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(Component))
			{
				UE::MeshPaintingCore::PropagateMeshPaintTextureToVertexColors(*StaticMeshComponent);
			}
		}
	};
}

#undef LOCTEXT_NAMESPACE
