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

void UDynamicMeshSelectionVisualizerV2::Initialize(UWorld* World)
{
	if (World == nullptr || ViewExtension.IsValid())
	{
		return;
	}

	ViewExtension = FSceneViewExtensions::NewExtension<FDynamicMeshSelectionSceneViewExtension>(World);
	ViewExtension->SetVisible(IsPresented());
}

void UDynamicMeshSelectionVisualizerV2::Shutdown()
{
	ViewExtension.Reset();
	CurrentSelectionMode.Reset();
	DirtyFlags = EGeometrySelectionVisualizerDirtyFlags::None;
}

void UDynamicMeshSelectionVisualizerV2::SetEnabled(bool bEnabledIn)
{
	if (bEnabled == bEnabledIn)
	{
		return;
	}

	bEnabled = bEnabledIn;

	if (ViewExtension.IsValid())
	{
		ViewExtension->SetVisible(IsPresented());
	}
}

void UDynamicMeshSelectionVisualizerV2::SetInActiveTransformation(bool bInActiveTransformationIn)
{
	if (bInActiveTransformation == bInActiveTransformationIn)
	{
		return;
	}

	bInActiveTransformation = bInActiveTransformationIn;

	if (ViewExtension.IsValid())
	{
		ViewExtension->SetVisible(IsPresented());
	}
}

void UDynamicMeshSelectionVisualizerV2::MarkDirty(EGeometrySelectionVisualizerDirtyFlags Flags)
{
	EnumAddFlags(DirtyFlags, Flags);
}

void UDynamicMeshSelectionVisualizerV2::SetStyle(const FGeometrySelectionVisualizerStyle& StyleIn)
{
	// Force the alpha to be 1.0 for this visualizer, can relax this in the future if needed
	FGeometrySelectionVisualizerStyle Style = StyleIn;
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
	const FDynamicMeshChangeInfo& ChangeInfo, FDynamicMeshSelectables& Selectables)
{
	if (IsDeformationOnlyChange(ChangeInfo))
	{
		return;
	}

	if (CurrentSelectionMode.IsSet())
	{
		SetSelectable(CurrentSelectionMode.GetValue(), Selectables);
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

void UDynamicMeshSelectionVisualizerV2::SetLocalToWorld(const FTransform& LocalToWorld)
{
	if (ViewExtension.IsValid())
	{
		ViewExtension->SetLocalToWorld(LocalToWorld);
	}
}

void UDynamicMeshSelectionVisualizerV2::SetSelection(
	const FGeometrySelection& Selection, FDynamicMeshSelectables& Selectables)
{
	const FDynamicMeshSelectables::FSelectionMode SelectionMode(Selection);
	CurrentSelectionMode = SelectionMode;

	const bool bSelectableChanged = EnumHasAnyFlags(DirtyFlags, EGeometrySelectionVisualizerDirtyFlags::Selectable);
	if (bSelectableChanged)
	{
		SetSelectable(SelectionMode, Selectables);
	}

	const bool bSelectionChanged = bSelectableChanged || EnumHasAnyFlags(DirtyFlags,
		EGeometrySelectionVisualizerDirtyFlags::Selection | EGeometrySelectionVisualizerDirtyFlags::SoftSelection);
	if (bSelectionChanged && ViewExtension.IsValid())
	{
		FDynamicMeshSelectableBitMaskGPUPtr SelectionMask;
		if (FDynamicMeshSelectables::IsModeSupported(SelectionMode))
		{
			SelectionMask = Selectables.MakeMask(Selection);
		}

		ViewExtension->SetSelection(MoveTemp(SelectionMask));
	}

	EnumRemoveFlags(DirtyFlags, SelectionServedFlags);
}

void UDynamicMeshSelectionVisualizerV2::SetHover(
	const FGeometrySelection& HoverPreview, const FGeometrySelection& CurrentSelection,
	FDynamicMeshSelectables& Selectables)
{
	if (ViewExtension.IsValid())
	{
		const FDynamicMeshSelectables::FSelectionMode SelectionMode(CurrentSelection);
		FDynamicMeshSelectableBitMaskGPUPtr HoverMask;
		if (FDynamicMeshSelectables::IsModeSupported(SelectionMode))
		{
			const bool bHoverMatchesMode = HoverPreview.IsEmpty() == false
				&& FDynamicMeshSelectables::FSelectionMode(HoverPreview) == SelectionMode;
			if (bHoverMatchesMode)
			{
				HoverMask = Selectables.MakeMask(HoverPreview);
			}
			else
			{
				FGeometrySelection EmptyHover;
				EmptyHover.InitializeTypes(SelectionMode.ElementType, SelectionMode.TopologyType);
				HoverMask = Selectables.MakeMask(EmptyHover);
			}
		}

		ViewExtension->SetHover(MoveTemp(HoverMask));
	}

	EnumRemoveFlags(DirtyFlags, EGeometrySelectionVisualizerDirtyFlags::Hover);
}

void UDynamicMeshSelectionVisualizerV2::SetSelectable(
	const FDynamicMeshSelectables::FSelectionMode& Mode, FDynamicMeshSelectables& Selectables)
{
	if (ViewExtension.IsValid() == false)
	{
		return;
	}

	FDynamicMeshSelectableModeData::FRenderDataPtr ModeRenderData;
	if (FDynamicMeshSelectables::IsModeSupported(Mode))
	{
		ModeRenderData = Selectables.GetOrBuildModeData(Mode).RenderData;
	}

	ViewExtension->SetSelectable(MoveTemp(ModeRenderData));
}
