// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/Extensions/IOutlinerExtension.h"
#include "MVVM/ViewModels/ViewModel.h"

class FUICommandList;
class FSequencerNodeTree;

namespace UE::Sequencer
{
class FLinkedFilterViewModel;
enum class ELinkedFilterMode : uint8;

/** 
 * Hooks up Sequencer's own FLinkedFilterViewModel with the relevant systems.
 * 
 * Its responsibility is to handle updating any systems when the linked filtering mode changes.
 * For example:
 * - Calling IOutlinerExtension::SetFilteredOut when the item's filter state changes
 * - Causing the FSequencerNodeTree to refilter & refresh the tree view when the active FSequencerFilterBar is requested to refilter
 * - Binding commands that are bound by FSequencerFilterBar and making sure correct commands are executed depending on which one is active.
 */
class FLinkedFilteringMediator : public FViewModel
{
public:
	
	explicit FLinkedFilteringMediator(
		const TSharedRef<FSequencerNodeTree>& InNodeTree,
		const TSharedRef<FLinkedFilterViewModel>& InSequencerFilterViewModel
		);
	virtual ~FLinkedFilteringMediator() override;
	
	/** Binds the filter bar commands. */
	void BindCommands(const TSharedRef<FUICommandList>& InSequencerCommandList) const;
	
	/** Process the commands of the active filter bar. */
	bool ProcessCommandBindings(const FKeyEvent& InKeyEvent) const;
	
private:
	
	/** Needed to cause the tree view to refresh. */
	const TWeakPtr<FSequencerNodeTree> WeakNodeTree;
	
	/** Knows whether Sequencer is using linked or instanced filtering. */
	const TSharedRef<FLinkedFilterViewModel> SequencerFilterViewModel;
	
	/** @return The filter mode that Sequencer is currently using. */
	ELinkedFilterMode GetFilterMode() const;

	/** Schedules the IOutlinerExtensions to be updated with SetFilteredOut calls to reflect the state of the new filter bar. */
	void OnFilterModeChanged();
	
	/** Handles propagating the IOutlinerExtension's filter out state if the active filter bar is the linked one. */
	void OnFilterStateChanged_LinkedFilterBar(const TViewModelPtr<IOutlinerExtension>& InItem, bool bInIsFilteredOut) const;
	/** Propagates filter changes from the linked filter bar to the Sequencer tree.  */
	void OnRequestUpdate_LinkedFilterBar() const;
	
	/** Handles propagating the IOutlinerExtension's filter out state if the active filter bar is the instanced one. */
	void OnFilterStateChanged_InstancedFilterBar(const TViewModelPtr<IOutlinerExtension>& InItem, bool bInIsFilteredOut) const;
	/** Propagates filter changes from the instanced filter bar to the Sequencer tree.  */
	void OnRequestUpdate_InstancedFilterBar() const;
};
} // namespace UE::Sequencer
