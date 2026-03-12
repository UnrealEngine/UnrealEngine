// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/UICommandList.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

class FSequencer;
class FUICommandList;

namespace UE::Sequencer
{
class FLinkedFilterViewModel;

/** 
 * Manages a UI area that displays filters that can be linked or instanced.
 * It manages visibility of the filter pills and handles the related commands.
 */
class FFilterAreaManager : public FNoncopyable
{
public:
	
	explicit FFilterAreaManager(
		FName InFilterAreaConfigId,
		TWeakPtr<FSequencer> InWeakSequencer, 
		const TSharedRef<FLinkedFilterViewModel>& InFilterModel
		);
	
	/** Sets whether the filter bar pills should be visible. */
	void SetFilterBarVisible(bool bIsVisible);
	/** @return Whether the filter bar pills should be visible */
	bool IsFilterBarVisible() const;
	/** Inverts the filter bar pill visibility. */
	void ToggleFilterBarVisibility() { SetFilterBarVisible(!IsFilterBarVisible()); }
	
	const TSharedRef<FLinkedFilterViewModel>& GetFilterModel() const { return FilterModel; }
	const TSharedRef<FUICommandList>& GetFilterAreaCommandList() const { return CommandList; }
	
private:
	
	/** @see USequencerSettings::FindOrAddTrackFilterArea. */
	const FName FilterAreaConfigId;
	
	/** Used to get the settings, e.g. to save filter bar visbility. */
	const TWeakPtr<FSequencer> WeakSequencer;
	
	/** Manages the linked and unlinked filter state. */
	const TSharedRef<FLinkedFilterViewModel> FilterModel;
	
	/** Handles the user's commands, e.g. to change visibility. */
	const TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();
	
	void BindCommands();
};
}

