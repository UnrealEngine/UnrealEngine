// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshVertexStrokeTool.h"
#include "BaseGizmos/BrushStampIndicator.h"

#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "IMeshPaintComponentAdapter.h"
#include "InteractiveToolManager.h"
#include "Internationalization/Text.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "MeshPaintSelection.h"
#include "MeshPaintMeshQueries.h"
#include "MeshPaintTextureWeights.h"
#include "MeshPaintSession.h"
#include "ToolContextInterfaces.h"
#include "ToolDataVisualizer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshVertexStrokeTool)

#define LOCTEXT_NAMESPACE "MeshVertexStrokeTool"

namespace UE::MeshPaintingToolset::Private
{
	/** The forced LOD of a component as its own setting has it: 0 for none, else the LOD index plus one. */
	static int32 GetForcedLODSetting(UMeshComponent const* InComponent)
	{
		if (UStaticMeshComponent const* StaticMeshComponent = Cast<UStaticMeshComponent>(InComponent))
		{
			return StaticMeshComponent->ForcedLodModel;
		}
		if (USkeletalMeshComponent const* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InComponent))
		{
			return SkeletalMeshComponent->GetForcedLOD();
		}
		return 0;
	}

	static void SetForcedLODSetting(UMeshComponent* InComponent, const int32 InForcedLOD)
	{
		if (UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(InComponent))
		{
			StaticMeshComponent->SetForcedLodModel(InForcedLOD);
		}
		else if (USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InComponent))
		{
			SkeletalMeshComponent->SetForcedLOD(InForcedLOD);
		}
	}
}

/*
 * ToolBuilders
 */

bool UMeshVertexColorStrokeToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	// No registered backend is needed: vertex strokes are painted on the CPU, and show while they are painted.
	UE::MeshPaintingToolset::FMeshPaintSelection const* MeshPaintSelection = UE::MeshPaintingToolset::FindSelection(SceneState.ToolManager);
	return MeshPaintSelection != nullptr && MeshPaintSelection->SupportsVertexPaint();
}

UInteractiveTool* UMeshVertexColorStrokeToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	return NewObject<UMeshVertexColorStrokeTool>(SceneState.ToolManager);
}

bool UMeshVertexWeightStrokeToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	UE::MeshPaintingToolset::FMeshPaintSelection const* MeshPaintSelection = UE::MeshPaintingToolset::FindSelection(SceneState.ToolManager);
	return MeshPaintSelection != nullptr && MeshPaintSelection->SupportsVertexPaint();
}

UInteractiveTool* UMeshVertexWeightStrokeToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	return NewObject<UMeshVertexWeightStrokeTool>(SceneState.ToolManager);
}

/*
 * Tool base
 */

UMeshVertexStrokeToolBase::UMeshVertexStrokeToolBase()
{
	PropertyClass = UMeshVertexStrokeToolProperties::StaticClass();
}

void UMeshVertexStrokeToolBase::Render(IToolsContextRenderAPI* RenderAPI)
{
	Super::Render(RenderAPI);

	// The indicator only draws its lines while the cursor is over a paint target.
	if (VertexProperties == nullptr || !VertexProperties->bShowVertices || BrushProperties == nullptr || BrushStampIndicator == nullptr || !BrushStampIndicator->bDrawIndicatorLines)
	{
		return;
	}
	UE::MeshPaintingToolset::FMeshPaintSelection* MeshPaintSelection = Selection;
	if (MeshPaintSelection == nullptr)
	{
		return;
	}

	// As the vertex paint tool that is not stroke based draws them.
	const FLinearColor PointColor(0.3f, 1.0f, 0.3f);
	const float PointSize = VertexProperties->VertexPreviewSize;
	constexpr double VisualBiasDistance = 0.15;
	const FVector BrushLocation = LastBrushStamp.WorldPosition;
	const double BrushRadius = (double)BrushProperties->Radius;

	FToolDataVisualizer Draw;
	Draw.BeginFrame(RenderAPI);
	TArray<uint32> Triangles;
	TSet<uint32> DrawnVertices;
	for (UMeshComponent const* Component : GetTargetComponents())
	{
		// The adapters of the subsystem are for the painted LOD, which is the one shown.
		const TSharedPtr<IMeshPaintComponentAdapter> Adapter = MeshPaintSelection->GetAdapterForComponent(Component);
		if (!Adapter.IsValid())
		{
			continue;
		}

		const FMatrix ComponentToWorld = Adapter->GetComponentToWorldMatrix();
		// Converted so the component space sphere covers at least the world space one under non uniform scale.
		const double ComponentSpaceRadius = BrushRadius / FMath::Max(ComponentToWorld.GetMinimumAxisScale(), UE_DOUBLE_KINDA_SMALL_NUMBER);
		Triangles.Reset();
		Adapter->FindTrianglesInSphere(ComponentToWorld.InverseTransformPosition(BrushLocation), ComponentSpaceRadius, Triangles);

		TArray<FVector> const& Vertices = Adapter->GetMeshVertices();
		TArray<uint32> const& Indices = Adapter->GetMeshIndices();
		DrawnVertices.Reset();
		for (const uint32 TriangleIndex : Triangles)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 VertexIndex = Indices[TriangleIndex * 3 + Corner];
				bool bAlreadyDrawn = false;
				DrawnVertices.Add(VertexIndex, &bAlreadyDrawn);
				if (bAlreadyDrawn)
				{
					continue;
				}
				const FVector WorldPosition = ComponentToWorld.TransformPosition(Vertices[VertexIndex]);
				if (FVector::DistSquared(WorldPosition, BrushLocation) <= FMath::Square(BrushRadius))
				{
					Draw.DrawPoint(WorldPosition + LastBrushStamp.WorldNormal * VisualBiasDistance, PointColor, PointSize, true);
				}
			}
		}
	}
	Draw.EndFrame();
}

void UMeshVertexStrokeToolBase::Setup()
{
	Super::Setup();

	VertexProperties = Cast<UMeshVertexStrokeToolProperties>(BrushProperties);
}

void UMeshVertexStrokeToolBase::OnSessionReleased()
{
	// The components get their own LOD choice back when the tool ends.
	bPaintSpecificLOD = false;
	PaintLODIndex = 0;
	UpdateForcedLODs();
	ForcedComponents.Empty();
}

bool UMeshVertexStrokeToolBase::IsMeshAdapterSupported(TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter) const
{
	return MeshAdapter.IsValid() && MeshAdapter->SupportsVertexPaint();
}

void UMeshVertexStrokeToolBase::GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const
{
	OutVisualization.PaintMode = EMeshPaintVisualizePaintMode::VertexColor;
}

bool UMeshVertexStrokeToolBase::IsValidForSelection() const
{
	UE::MeshPaintingToolset::FMeshPaintSelection const* MeshPaintSelection = Selection;
	return MeshPaintSelection != nullptr && MeshPaintSelection->SupportsVertexPaint();
}

int32 UMeshVertexStrokeToolBase::GetPaintLODIndex() const
{
	return bPaintSpecificLOD ? PaintLODIndex : 0;
}

bool UMeshVertexStrokeToolBase::IsPaintingSpecificLOD() const
{
	return bPaintSpecificLOD;
}

bool UMeshVertexStrokeToolBase::TickTargets()
{
	if (VertexProperties == nullptr)
	{
		return false;
	}

	// The properties are followed from here, whatever changed them: the details panel, the LOD hotkeys or a selection with fewer LODs.
	const bool bNewPaintSpecificLOD = VertexProperties->bPaintOnSpecificLOD;
	int32 NewPaintLODIndex = 0;
	if (bNewPaintSpecificLOD)
	{
		NewPaintLODIndex = FMath::Clamp(VertexProperties->LODIndex, 0, GetMaxLODIndexToPaint());
		if (VertexProperties->LODIndex != NewPaintLODIndex)
		{
			VertexProperties->LODIndex = NewPaintLODIndex;
			NotifyOfPropertyChangeByTool(VertexProperties);
		}
	}

	if (bNewPaintSpecificLOD == bPaintSpecificLOD && NewPaintLODIndex == PaintLODIndex)
	{
		UpdateForcedLODs();
		return false;
	}

	// The LOD of a stroke is fixed when it starts, and its paint geometry is the one of that LOD.
	CancelStroke();

	bPaintSpecificLOD = bNewPaintSpecificLOD;
	PaintLODIndex = NewPaintLODIndex;
	UpdateForcedLODs();
	return true;
}

void UMeshVertexStrokeToolBase::OnTargetsRecached()
{
	UpdateForcedLODs();
}

int32 UMeshVertexStrokeToolBase::GetMaxLODIndexToPaint() const
{
	UE::MeshPaintingToolset::FMeshPaintSelection* MeshPaintSelection = Selection;
	if (MeshPaintSelection == nullptr)
	{
		return 0;
	}

	int32 MaxLODIndex = TNumericLimits<int32>::Max();
	for (UMeshComponent const* MeshComponent : MeshPaintSelection->GetSelectedComponents())
	{
		int32 NumLODs = 0;
		if (MeshComponent != nullptr && UE::MeshPaintingCore::TryGetNumberOfLODs(*MeshComponent, NumLODs) && NumLODs > 0)
		{
			MaxLODIndex = FMath::Min(MaxLODIndex, NumLODs - 1);
		}
	}
	return (MaxLODIndex == TNumericLimits<int32>::Max()) ? 0 : MaxLODIndex;
}

void UMeshVertexStrokeToolBase::UpdateForcedLODs()
{
	using namespace UE::MeshPaintingToolset::Private;

	TArray<UMeshComponent*> Components;
	if (bPaintSpecificLOD)
	{
		Components = GetTargetComponents();
	}

	// What is not forced now has the setting it had before, which may be a forced LOD of its own. The entry stays, because
	// the undo of a stroke can bring the forced LOD back for as long as the tool lives.
	for (int32 ForcedIndex = ForcedComponents.Num() - 1; ForcedIndex >= 0; --ForcedIndex)
	{
		FForcedComponent const& Forced = ForcedComponents[ForcedIndex];
		UMeshComponent* Component = Forced.Component.Get();
		if (Component == nullptr)
		{
			ForcedComponents.RemoveAtSwap(ForcedIndex);
		}
		else if (!Components.Contains(Component) && GetForcedLODSetting(Component) != Forced.PreviousForcedLOD)
		{
			SetForcedLODSetting(Component, Forced.PreviousForcedLOD);
		}
	}

	const int32 ForcedLOD = PaintLODIndex + 1;
	for (UMeshComponent* Component : Components)
	{
		const bool bKnown = ForcedComponents.ContainsByPredicate([Component](FForcedComponent const& InForced)
		{
			return InForced.Component == Component;
		});
		if (!bKnown)
		{
			FForcedComponent& Forced = ForcedComponents.AddDefaulted_GetRef();
			Forced.Component = Component;
			Forced.PreviousForcedLOD = GetForcedLODSetting(Component);
		}
		if (GetForcedLODSetting(Component) != ForcedLOD)
		{
			SetForcedLODSetting(Component, ForcedLOD);
		}
	}
}

void UMeshVertexStrokeToolBase::CycleMeshLODs(const int32 InDirection)
{
	if (VertexProperties == nullptr || !VertexProperties->bPaintOnSpecificLOD)
	{
		return;
	}

	// The next tick follows the property.
	const int32 NumLODs = GetMaxLODIndexToPaint() + 1;
	VertexProperties->Modify();
	VertexProperties->LODIndex = ((VertexProperties->LODIndex + InDirection) % NumLODs + NumLODs) % NumLODs;
	NotifyOfPropertyChangeByTool(VertexProperties);
}

TPimplPtr<FMeshPaintStroke> UMeshVertexStrokeToolBase::MakeStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, FText const& InDescription)
{
	return MakePimpl<FMeshPaintStroke>(InComponents, EMeshPaintStrokeTarget::VertexColor, InBrush, InDescription, Session);
}

FMeshPaintBrush UMeshVertexStrokeToolBase::MakeBrush() const
{
	FMeshPaintBrush Brush;
	Brush.Radius = BrushProperties->Radius;
	// The strength is the opacity of the stroke, as for the texture strokes.
	Brush.Strength = BrushProperties->Strength;
	Brush.Falloff = 1.0f - BrushProperties->Hardness;
	if (VertexProperties != nullptr)
	{
		Brush.bOnlyFrontFacing = VertexProperties->bOnlyFrontFacing;
		Brush.BackfaceAngle = VertexProperties->BackfaceAngle;
		Brush.Flow = VertexProperties->Flow;
	}

	Brush.LODIndex = GetPaintLODIndex();
	// A stroke on a specific LOD stays on it, also when that LOD is 0, where propagating would overwrite the other LODs.
	Brush.bPropagateToLODs = !bPaintSpecificLOD;

	SetBrushColors(Brush);
	return Brush;
}

float UMeshVertexStrokeToolBase::GetDabSpacingFraction() const
{
	return (VertexProperties != nullptr) ? VertexProperties->DabSpacing : Super::GetDabSpacingFraction();
}

bool UMeshVertexStrokeToolBase::IsAirbrushEnabled() const
{
	return VertexProperties != nullptr && VertexProperties->bAirbrush;
}

/*
 * Vertex color tool
 */

UMeshVertexColorStrokeTool::UMeshVertexColorStrokeTool()
{
	PropertyClass = UMeshVertexColorStrokeToolProperties::StaticClass();
}

void UMeshVertexColorStrokeTool::Setup()
{
	Super::Setup();

	ColorProperties = Cast<UMeshVertexColorStrokeToolProperties>(BrushProperties);
}

void UMeshVertexColorStrokeTool::SetBrushColors(FMeshPaintBrush& InOutBrush) const
{
	if (ColorProperties == nullptr)
	{
		return;
	}

	InOutBrush.PaintColor = ColorProperties->PaintColor;
	InOutBrush.EraseColor = ColorProperties->EraseColor;
	InOutBrush.bWriteRed = ColorProperties->bWriteRed;
	InOutBrush.bWriteGreen = ColorProperties->bWriteGreen;
	InOutBrush.bWriteBlue = ColorProperties->bWriteBlue;
	InOutBrush.bWriteAlpha = ColorProperties->bWriteAlpha;
}

void UMeshVertexColorStrokeTool::SwapColors()
{
	if (ColorProperties == nullptr)
	{
		return;
	}

	ColorProperties->Modify();
	Swap(ColorProperties->PaintColor, ColorProperties->EraseColor);
}

FText UMeshVertexColorStrokeTool::GetStartMessage() const
{
	return LOCTEXT("OnStartVertexColorStrokeTool", "Paint vertex colors on selected meshes. Hold Shift to paint the erase color. Use the Color View Mode to preview your applied changes.");
}

FText UMeshVertexColorStrokeTool::GetStrokeDescription() const
{
	return LOCTEXT("VertexColorStrokeTransaction", "Vertex Paint");
}

FText UMeshVertexColorStrokeTool::GetFillDescription() const
{
	return LOCTEXT("FillVertexColorTransaction", "Fill Vertex Colors");
}

/*
 * Vertex weight tool
 */

UMeshVertexWeightStrokeTool::UMeshVertexWeightStrokeTool()
{
	PropertyClass = UMeshVertexWeightStrokeToolProperties::StaticClass();
}

void UMeshVertexWeightStrokeTool::Setup()
{
	Super::Setup();

	WeightProperties = Cast<UMeshVertexWeightStrokeToolProperties>(BrushProperties);
}

void UMeshVertexWeightStrokeTool::SetBrushColors(FMeshPaintBrush& InOutBrush) const
{
	if (WeightProperties == nullptr)
	{
		return;
	}

	// The color of a texture having all the weight. Blending toward it moves every weight toward that state.
	const int32 NumWeights = (int32)WeightProperties->TextureWeightType;
	const int32 PaintWeightIndex = FMath::Clamp((int32)WeightProperties->PaintTextureWeightIndex, 0, NumWeights - 1);
	const int32 EraseWeightIndex = FMath::Clamp((int32)WeightProperties->EraseTextureWeightIndex, 0, NumWeights - 1);
	InOutBrush.PaintColor = UE::MeshPaintingToolset::GenerateColorForTextureWeight(NumWeights, PaintWeightIndex);
	InOutBrush.EraseColor = UE::MeshPaintingToolset::GenerateColorForTextureWeight(NumWeights, EraseWeightIndex);

	// Only the channels that hold weights are written: alpha for two textures, RGB for three, all four for four and five.
	const bool bWriteColor = NumWeights != 2;
	InOutBrush.bWriteRed = bWriteColor;
	InOutBrush.bWriteGreen = bWriteColor;
	InOutBrush.bWriteBlue = bWriteColor;
	InOutBrush.bWriteAlpha = NumWeights != 3;
}

void UMeshVertexWeightStrokeTool::SwapColors()
{
	if (WeightProperties == nullptr)
	{
		return;
	}

	WeightProperties->Modify();
	Swap(WeightProperties->PaintTextureWeightIndex, WeightProperties->EraseTextureWeightIndex);
}

FText UMeshVertexWeightStrokeTool::GetStartMessage() const
{
	return LOCTEXT("OnStartVertexWeightStrokeTool", "Paint vertex weights on selected meshes. Hold Shift to paint the erase texture.");
}

FText UMeshVertexWeightStrokeTool::GetStrokeDescription() const
{
	return LOCTEXT("VertexWeightStrokeTransaction", "Vertex Weight Paint");
}

FText UMeshVertexWeightStrokeTool::GetFillDescription() const
{
	return LOCTEXT("FillVertexWeightTransaction", "Fill Vertex Weights");
}

#undef LOCTEXT_NAMESPACE
