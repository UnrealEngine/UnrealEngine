// Copyright Epic Games, Inc. All Rights Reserved.

#include "FilterAreaCommandBinder.h"

#include "Filters/SequencerTrackFilterCommands.h"
#include "Sequencer.h"
#include "SequencerSettings.h"

namespace UE::Sequencer
{
FFilterAreaCommandBinder::FFilterAreaCommandBinder(FName InFilterAreaConfigId, TWeakPtr<FSequencer> InWeakSequencer)
	: FilterAreaConfigId(InFilterAreaConfigId)
	, WeakSequencer(MoveTemp(InWeakSequencer))
{
	BindCommands();
}

FFilterAreaCommandBinder::~FFilterAreaCommandBinder()
{
	// The command list may be referenced externally.
	UnbindCommands();
}

void FFilterAreaCommandBinder::SetFilterBarVisible(bool bIsVisible)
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

bool FFilterAreaCommandBinder::IsFilterBarVisible() const
{
	const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin();
	USequencerSettings* Settings = SequencerPin ? SequencerPin->GetSequencerSettings() : nullptr;
	
	constexpr bool bSaveConfig = false; // Saving unnecessary because we're just getting info and using the default if not found.
	return Settings && Settings->FindOrAddTrackFilterArea(FilterAreaConfigId, bSaveConfig).IsFilterBarVisible();
}

void FFilterAreaCommandBinder::SetPreserveFiltersOnUnlink(bool bValue)
{
	const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin();
	USequencerSettings* Settings = SequencerPin ? SequencerPin->GetSequencerSettings() : nullptr;
	if (Settings)
	{
		constexpr bool bSaveConfig = false; // Saving unnecessary because we'll save right after settings
		Settings->FindOrAddTrackFilterArea(FilterAreaConfigId, bSaveConfig).SetPreserveFiltersOnUnlink(bValue);
		Settings->SaveConfig();
	}
}

bool FFilterAreaCommandBinder::GetPreserveFiltersOnUnlink() const
{
	const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin();
	USequencerSettings* Settings = SequencerPin ? SequencerPin->GetSequencerSettings() : nullptr;
	
	constexpr bool bSaveConfig = false; // Saving unnecessary because we're just getting info and using the default if not found.
	return Settings && Settings->FindOrAddTrackFilterArea(FilterAreaConfigId, bSaveConfig).GetPreserveFiltersOnUnlink();
}

void FFilterAreaCommandBinder::BindCommands()
{
	FSequencerTrackFilterCommands& FilterCommands = FSequencerTrackFilterCommands::Get();
	
	CommandList->MapAction(
		FilterCommands.ToggleFilterBarVisibility,
		FExecuteAction::CreateRaw(this, &FFilterAreaCommandBinder::ToggleFilterBarVisibility),
		FCanExecuteAction::CreateLambda([]{ return true; }),
		FIsActionChecked::CreateRaw(this, &FFilterAreaCommandBinder::IsFilterBarVisible)
		);
	
	CommandList->MapAction(
		FilterCommands.TogglePreserveFiltersOnUnlink,
		FExecuteAction::CreateRaw(this, &FFilterAreaCommandBinder::TogglePreserveFiltersOnUnlink),
		FCanExecuteAction::CreateLambda([]{ return true; }),
		FIsActionChecked::CreateRaw(this, &FFilterAreaCommandBinder::GetPreserveFiltersOnUnlink)
	);
}

void FFilterAreaCommandBinder::UnbindCommands()
{
	FSequencerTrackFilterCommands& FilterCommands = FSequencerTrackFilterCommands::Get();
	CommandList->UnmapAction(FilterCommands.ToggleFilterBarVisibility);
	CommandList->UnmapAction(FilterCommands.TogglePreserveFiltersOnUnlink);
}
} // namespace UE::Sequencer
