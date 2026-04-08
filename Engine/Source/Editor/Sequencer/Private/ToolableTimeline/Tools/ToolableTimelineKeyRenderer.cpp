// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolableTimelineKeyRenderer.h"
#include "SequencerSelectedKey.h"
#include "MVVM/Views/KeyRenderer.h"
#include "SequencerSelectionPreview.h"
#include "MVVM/Selection/Selection.h"
#include "ToolableTimeline/ToolableTimelineKeySelection.h"

#define LOCTEXT_NAMESPACE "ToolableTimelineKeyRenderer"

namespace UE::Sequencer::ToolableTimeline
{

FToolableTimelineKeyRenderer::FToolableTimelineKeyRenderer(const FToolableTimelineKeySelection& InKeySelection)
{
	SelectedKeys = InKeySelection.GetSelectedKeys();
	HoveredKeys = InKeySelection.GetHoveredKeys();
}

bool FToolableTimelineKeyRenderer::HasAnySelectedKeys() const
{
	return SelectedKeys.Num() != 0;
}

bool FToolableTimelineKeyRenderer::HasAnyPreviewSelectedKeys() const
{
	return SelectionPreview && SelectionPreview->Num() != 0;
}

bool FToolableTimelineKeyRenderer::HasAnyHoveredKeys() const
{
	return HoveredKeys.Num() != 0;
}

bool FToolableTimelineKeyRenderer::IsKeySelected(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const
{
	for (const FSequencerSelectedKey& Key : SelectedKeys)
	{
		if (Key.KeyHandle == InKey)
		{
			return true;
		}
	}
	return false;
}

bool FToolableTimelineKeyRenderer::IsKeyHovered(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const
{
	for (const FSequencerSelectedKey& Key : HoveredKeys)
	{
		if (Key.KeyHandle == InKey)
		{
			return true;
		}
	}
	return false;
}

EKeySelectionPreviewState FToolableTimelineKeyRenderer::GetPreviewSelectionState(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const
{
	if (!SelectionPreview)
	{
		return EKeySelectionPreviewState::Undefined;
	}

	if (const ESelectionPreviewState* State = SelectionPreview->Find(InKey))
	{
		switch(*State)
		{
		case ESelectionPreviewState::Undefined:   return EKeySelectionPreviewState::Undefined;
		case ESelectionPreviewState::Selected:    return EKeySelectionPreviewState::Selected;
		case ESelectionPreviewState::NotSelected: return EKeySelectionPreviewState::NotSelected;
		}
	}

	return EKeySelectionPreviewState::Undefined;
}

} // namespace UE::Sequencer::ToolableTimeline

#undef LOCTEXT_NAMESPACE
