// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectionVisualizerV2.h"

#include "SceneViewExtension.h"
#include "Selection/DynamicMeshSelectionSceneViewExtension.h"

using namespace UE::Geometry;

namespace DynamicMeshSelectionVisualizerV2Locals
{

constexpr EGeometrySelectionVisualizerDirtyFlags SelectionServedFlags =
	EGeometrySelectionVisualizerDirtyFlags::Selectable
	| EGeometrySelectionVisualizerDirtyFlags::Selection
	| EGeometrySelectionVisualizerDirtyFlags::SoftSelection;

} // namespace DynamicMeshSelectionVisualizerV2Locals

using namespace DynamicMeshSelectionVisualizerV2Locals;

void UDynamicMeshSelectionVisualizerV2::Initialize(UWorld* InWorld)
{
	if (InWorld == nullptr || ViewExtension.IsValid())
	{
		return;
	}

	ViewExtension = FSceneViewExtensions::NewExtension<FDynamicMeshSelectionSceneViewExtension>(InWorld);
	ViewExtension->SetVisible(IsPresented());
}

void UDynamicMeshSelectionVisualizerV2::Shutdown()
{
	ViewExtension.Reset();
	CurrentSelectionMode.Reset();
	DirtyFlags = EGeometrySelectionVisualizerDirtyFlags::None;
}

void UDynamicMeshSelectionVisualizerV2::SetEnabled(bool bInEnabled)
{
	if (bEnabled == bInEnabled)
	{
		return;
	}

	bEnabled = bInEnabled;

	if (ViewExtension.IsValid())
	{
		ViewExtension->SetVisible(IsPresented());
	}
}

void UDynamicMeshSelectionVisualizerV2::SetInActiveTransformation(bool bInInActiveTransformation)
{
}

void UDynamicMeshSelectionVisualizerV2::MarkDirty(EGeometrySelectionVisualizerDirtyFlags InFlags)
{
	EnumAddFlags(DirtyFlags, InFlags);
}

void UDynamicMeshSelectionVisualizerV2::SetStyle(const FGeometrySelectionVisualizerStyle& InStyle)
{
	// Force the alpha to be 1.0 for this visualizer, can relax this in the future if needed
	FGeometrySelectionVisualizerStyle Style = InStyle;
	Style.Unselected.A = 1.0f;
	Style.Selected.A = 1.0f;
	Style.HoverOverSelected.A = 1.0f;
	Style.HoverOverUnselected.A = 1.0f;
	Style.SoftSelected.A = 1.0f;

	if (ViewExtension.IsValid())
	{
		ViewExtension->SetStyle(Style);
	}
}

void UDynamicMeshSelectionVisualizerV2::HandleSelectablesChanged(
	const FDynamicMeshChangeInfo& InChangeInfo, FDynamicMeshSelectables& InOutSelectables)
{
	if (IsDeformationOnlyChange(InChangeInfo))
	{
		return;
	}

	if (CurrentSelectionMode.IsSet())
	{
		SetSelectable(CurrentSelectionMode.GetValue(), InOutSelectables);
	}
}

bool UDynamicMeshSelectionVisualizerV2::IsSelectionDirty() const
{
	return IsPresented() && EnumHasAnyFlags(DirtyFlags, SelectionServedFlags);
}

bool UDynamicMeshSelectionVisualizerV2::IsHoverDirty() const
{
	return IsPresented() && EnumHasAnyFlags(DirtyFlags, EGeometrySelectionVisualizerDirtyFlags::Hover);
}

void UDynamicMeshSelectionVisualizerV2::SetLocalToWorld(const FTransform& InLocalToWorld)
{
	if (ViewExtension.IsValid())
	{
		ViewExtension->SetLocalToWorld(InLocalToWorld);
	}
}

void UDynamicMeshSelectionVisualizerV2::SetSelection(
	const FGeometrySelection& InSelection, FDynamicMeshSelectables& InOutSelectables)
{
	const FDynamicMeshSelectables::FSelectionMode SelectionMode(InSelection);
	CurrentSelectionMode = SelectionMode;

	const bool bSelectableChanged = EnumHasAnyFlags(DirtyFlags, EGeometrySelectionVisualizerDirtyFlags::Selectable);
	if (bSelectableChanged)
	{
		SetSelectable(SelectionMode, InOutSelectables);
	}

	const bool bSelectionChanged = bSelectableChanged || EnumHasAnyFlags(DirtyFlags,
		EGeometrySelectionVisualizerDirtyFlags::Selection | EGeometrySelectionVisualizerDirtyFlags::SoftSelection);
	if (bSelectionChanged && ViewExtension.IsValid())
	{
		FDynamicMeshSelectableBitMaskGPUPtr SelectionMask;
		FDynamicMeshSelectableSoftWeightsGPUPtr SoftWeights;
		if (FDynamicMeshSelectables::IsModeSupported(SelectionMode))
		{
			SelectionMask = InOutSelectables.MakeMask(InSelection);
			if (InSelection.SoftSelectedVertices.IsEmpty() == false)
			{
				SoftWeights = InOutSelectables.MakeSoftWeights(InSelection);
			}
		}

		ViewExtension->SetSelection(MoveTemp(SelectionMask), MoveTemp(SoftWeights));
	}

	EnumRemoveFlags(DirtyFlags, SelectionServedFlags);
}

void UDynamicMeshSelectionVisualizerV2::SetHover(
	const FGeometrySelection& InHoverPreview, const FGeometrySelection& InCurrentSelection,
	FDynamicMeshSelectables& InOutSelectables)
{
	if (ViewExtension.IsValid())
	{
		const FDynamicMeshSelectables::FSelectionMode SelectionMode(InCurrentSelection);
		FDynamicMeshSelectableBitMaskGPUPtr HoverMask;
		if (FDynamicMeshSelectables::IsModeSupported(SelectionMode))
		{
			const bool bHoverMatchesMode = InHoverPreview.IsEmpty() == false
				&& FDynamicMeshSelectables::FSelectionMode(InHoverPreview) == SelectionMode;
			if (bHoverMatchesMode)
			{
				HoverMask = InOutSelectables.MakeMask(InHoverPreview);
			}
			else
			{
				FGeometrySelection EmptyHover;
				EmptyHover.InitializeTypes(SelectionMode.ElementType, SelectionMode.TopologyType);
				HoverMask = InOutSelectables.MakeMask(EmptyHover);
			}
		}

		ViewExtension->SetHover(MoveTemp(HoverMask));
	}

	EnumRemoveFlags(DirtyFlags, EGeometrySelectionVisualizerDirtyFlags::Hover);
}

void UDynamicMeshSelectionVisualizerV2::SetSelectable(
	const FDynamicMeshSelectables::FSelectionMode& InMode, FDynamicMeshSelectables& InOutSelectables)
{
	if (ViewExtension.IsValid() == false)
	{
		return;
	}

	FDynamicMeshSelectableModeData::FRenderDataPtr ModeRenderData;
	if (FDynamicMeshSelectables::IsModeSupported(InMode))
	{
		ModeRenderData = InOutSelectables.GetOrBuildModeData(InMode).RenderData;
	}

	ViewExtension->SetSelectable(MoveTemp(ModeRenderData));
}
