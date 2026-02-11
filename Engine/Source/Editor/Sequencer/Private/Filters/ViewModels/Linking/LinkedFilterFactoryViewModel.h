// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Filters/SequencerFilterBar.h"
#include "Filters/ViewModels/Linking/ILinkedFilterFactoryViewModel.h"
#include "HAL/Platform.h"

namespace UE::Sequencer
{
class FFilterEvaluator;
class FLinkedFilterViewModel;

class FLinkedFilterFactoryViewModel : public ILinkedFilterFactoryViewModel
{
public:
	
	explicit FLinkedFilterFactoryViewModel(
		FSequencer& InSequencer UE_LIFETIMEBOUND,
		const TSharedRef<FSequencerFilterBar>& InSharedFilterBar,
		const TSharedRef<FFilterEvaluator> InFilterEvaluator
		);
	
	/** @return View model that manages linked and instanced filter state for your UI.  */
	TSharedRef<FLinkedFilterViewModel> MakeFilteringModelImpl(const FMakeLinkedFilterViewModelArgs& InArgs) const;
	
	//~ Begin ILinkedFilterFactoryViewModel
	virtual TSharedRef<ILinkedFilterViewModel> MakeFilteringModel(const FMakeLinkedFilterViewModelArgs& InArgs) override;
	//~ End ILinkedFilterFactoryViewModel
	
private:
	
	/** Sequencer */
	FSequencer& Sequencer;
	
	/** The filter bar instance that model edit when they are in linked mode. All created models reference this. */
	const TSharedRef<FSequencerFilterBar> SharedFilterBar;
	
	/** Instance that the active filter bar instances are registered with. This way Sequencer will issue a refilter eventually. */
	const TSharedRef<FFilterEvaluator> FilterEvaluator;
};
} // namespace UE::Sequencer
