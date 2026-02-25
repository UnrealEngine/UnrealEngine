// Copyright Epic Games, Inc. All Rights Reserved.

#include "Filters/Filters/SequencerTrackFilter_Selected.h"
#include "Filters/SequencerFilterBar.h"
#include "Filters/SequencerTrackFilterCommands.h"
#include "ISequencer.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "Selection.h"

using namespace UE::Sequencer;

#define LOCTEXT_NAMESPACE "SequencerTrackFilter_Selected"

FSequencerTrackFilter_Selected::FSequencerTrackFilter_Selected(ISequencerTrackFilters& InFilterInterface, TSharedPtr<FFilterCategory> InCategory)
	: FSequencerTrackFilter(InFilterInterface, MoveTemp(InCategory))
{
}

FSequencerTrackFilter_Selected::~FSequencerTrackFilter_Selected()
{
	UnbindSelectionChanged();
}

void FSequencerTrackFilter_Selected::BindSelectionChanged()
{
	if (!OnSelectionChangedHandle.IsValid())
	{
		OnSelectionChangedHandle = USelection::SelectionChangedEvent.AddRaw(this, &FSequencerTrackFilter_Selected::OnSelectionChanged);
	}
}

void FSequencerTrackFilter_Selected::UnbindSelectionChanged()
{
	if (OnSelectionChangedHandle.IsValid())
	{
		USelection::SelectionChangedEvent.Remove(OnSelectionChangedHandle);
		OnSelectionChangedHandle.Reset();
	}
}

bool FSequencerTrackFilter_Selected::ShouldUpdateOnTrackValueChanged() const
{
	return true;
}

FText FSequencerTrackFilter_Selected::GetDefaultToolTipText() const
{
	return LOCTEXT("SequencerTrackFilter_SelectedToolTip", "Show only track selected in the viewport");
}

TSharedPtr<FUICommandInfo> FSequencerTrackFilter_Selected::GetToggleCommand() const
{
	return FSequencerTrackFilterCommands::Get().ToggleFilter_Selected;
}

void FSequencerTrackFilter_Selected::ActiveStateChanged(const bool bInActive)
{
	FSequencerTrackFilter::ActiveStateChanged(bInActive);

	if (bInActive)
	{
		BindSelectionChanged();
	}
	else
	{
		UnbindSelectionChanged();
	}
}

FText FSequencerTrackFilter_Selected::GetDisplayName() const
{
	return LOCTEXT("SequencerTrackFilter_Selected", "Selected");
}

FSlateIcon FSequencerTrackFilter_Selected::GetIcon() const
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.SelectInViewport"));
}

FString FSequencerTrackFilter_Selected::GetName() const
{
	return StaticName();
}

bool FSequencerTrackFilter_Selected::PassesFilter(FSequencerTrackFilterType InItem) const
{
	const TSharedPtr<FSequencerEditorViewModel> ViewModel = GetSequencer().GetViewModel();
	if (!ViewModel.IsValid())
	{
		return false;
	}

	const TSharedPtr<FSequencerSelection> SequencerSelection = ViewModel->GetSelection();
	if (!SequencerSelection.IsValid())
	{
		return false;
	}

	for (const FViewModelPtr& SelectedNode : SequencerSelection->Outliner)
	{
		if (!SelectedNode.IsValid())
		{
			continue;
		}

		for (FParentFirstChildIterator It(SelectedNode, /*bIncludeThis=*/true); It; ++It)
		{
			if (*It == InItem)
			{
				return true;
			}
		}
	}

	return false;
}

void FSequencerTrackFilter_Selected::OnSelectionChanged(UObject* const InObject)
{
	FilterInterface.RequestFilterUpdate();
}

void FSequencerTrackFilter_Selected::ToggleShowOnlySelectedTracks()
{
	SetActive(!IsActive());
}

#undef LOCTEXT_NAMESPACE
