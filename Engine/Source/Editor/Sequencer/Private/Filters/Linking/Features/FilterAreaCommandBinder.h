// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/UICommandList.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

class FSequencer;

namespace UE::Sequencer
{
/** 
 * Binds the commands that affect a filter area. 
 * This is mostly for toggling settings that affect the filter bar regardless of whether it is in linked or unlinked state.
 */
class FFilterAreaCommandBinder : public FNoncopyable
{
public:
	
	explicit FFilterAreaCommandBinder(FName InFilterAreaConfigId, TWeakPtr<FSequencer> InWeakSequencer);
	~FFilterAreaCommandBinder();
	
	/** Sets whether the filter bar pills should be visible. */
	void SetFilterBarVisible(bool bIsVisible);
	/** @return Whether the filter bar pills should be visible */
	bool IsFilterBarVisible() const;
	/** Inverts the filter bar pill visibility. */
	void ToggleFilterBarVisibility() { SetFilterBarVisible(!IsFilterBarVisible()); }
	
	/** Sets whether the linked filter state is copied into the unlinked filter bar state when switching into unlinked filter state. */
	void SetPreserveFiltersOnUnlink(bool bValue);
	/** @return Whether the linked filter state is copied into the unlinked filter bar state when switching into unlinked filter state. */
	bool GetPreserveFiltersOnUnlink() const;
	/** Inverts preservation of linked filter state setting. */
	void TogglePreserveFiltersOnUnlink() { SetPreserveFiltersOnUnlink(!GetPreserveFiltersOnUnlink()); }
	
	const TSharedRef<FUICommandList>& GetFilterAreaCommandList() const { return CommandList; }
	
private:
	
	/** @see USequencerSettings::FindOrAddTrackFilterArea. */
	const FName FilterAreaConfigId;
	/** Used to get the settings, e.g. to save filter bar visbility. */
	const TWeakPtr<FSequencer> WeakSequencer;
	
	/** Handles the user's commands, e.g. to change visibility. */
	const TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();
	
	void BindCommands();
	void UnbindCommands();
};
} // namespace UE::Sequencer


