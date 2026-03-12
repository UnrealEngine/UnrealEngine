// Copyright Epic Games, Inc. All Rights Reserved.

#include "FilterAreaManager.h"

#include "Sequencer.h"
#include "Filters/SequencerTrackFilterCommands.h"

namespace UE::Sequencer
{
FFilterAreaManager::FFilterAreaManager(
	FName InFilterAreaConfigId,
	TWeakPtr<FSequencer> InWeakSequencer, 
	const TSharedRef<FLinkedFilterViewModel>& InFilterModel
	)
	: FilterAreaConfigId(InFilterAreaConfigId)
	, WeakSequencer(MoveTemp(InWeakSequencer))
	, FilterModel(InFilterModel)
{
	BindCommands();
}

void FFilterAreaManager::SetFilterBarVisible(bool bIsVisible)
{
	const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin();
	USequencerSettings* Settings = SequencerPin ? SequencerPin->GetSequencerSettings() : nullptr;
	if (Settings)
	{
		constexpr bool bSaveConfig = false; // Saving unnecessary because we'll save right after settings
		Settings->FindOrAddTrackFilterArea(FilterAreaConfigId, bSaveConfig).SetIsFilterBarVisible(bIsVisible);
		Settings->SaveConfig();
	}
}

bool FFilterAreaManager::IsFilterBarVisible() const
{
	const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin();
	USequencerSettings* Settings = SequencerPin ? SequencerPin->GetSequencerSettings() : nullptr;
	
	constexpr bool bSaveConfig = false; // Saving unnecessary because we're just getting info and using the default if not found.
	return Settings && Settings->FindOrAddTrackFilterArea(FilterAreaConfigId, bSaveConfig).IsFilterBarVisible();
}

void FFilterAreaManager::BindCommands()
{
	FSequencerTrackFilterCommands& FilterCommands = FSequencerTrackFilterCommands::Get();
	
	CommandList->MapAction(
		FilterCommands.ToggleFilterBarVisibility,
		FExecuteAction::CreateRaw(this, &FFilterAreaManager::ToggleFilterBarVisibility),
		FCanExecuteAction::CreateLambda([]{ return true; }),
		FIsActionChecked::CreateRaw(this, &FFilterAreaManager::IsFilterBarVisible)
		);
}
}
