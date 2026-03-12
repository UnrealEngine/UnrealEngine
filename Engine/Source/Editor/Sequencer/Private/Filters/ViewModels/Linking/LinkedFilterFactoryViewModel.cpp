// Copyright Epic Games, Inc. All Rights Reserved.

#include "LinkedFilterFactoryViewModel.h"

#include "LinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/MakeLinkedFilterViewModelArgs.h"

namespace UE::Sequencer
{
FLinkedFilterFactoryViewModel::FLinkedFilterFactoryViewModel(
	FSequencer& InSequencer UE_LIFETIMEBOUND,
	const TSharedRef<FSequencerFilterBar>& InSharedFilterBar,
	const TSharedRef<FFilterEvaluator> InFilterEvaluator
	)
	: Sequencer(InSequencer)
	, SharedFilterBar(InSharedFilterBar)
	, FilterEvaluator(InFilterEvaluator)
{}

TSharedRef<FLinkedFilterViewModel> FLinkedFilterFactoryViewModel::MakeFilteringModelImpl(const FMakeLinkedFilterViewModelArgs& InArgs) const
{
	const TSharedRef<FSequencerFilterBar> InstancedFilterBar = MakeShared<FSequencerFilterBar>(
		FFilterBarInitArgs(Sequencer, InArgs.ConfigSubIdentifier, InArgs.UnlinkedFilterFlags)
		);
	InstancedFilterBar->BindCommands();
	return MakeShared<FLinkedFilterViewModel>(SharedFilterBar, InstancedFilterBar, FilterEvaluator);
}

TSharedRef<ILinkedFilterViewModel> FLinkedFilterFactoryViewModel::MakeFilteringModel(const FMakeLinkedFilterViewModelArgs& InArgs)
{
	return MakeFilteringModelImpl(InArgs);
}
} // namespace UE::Sequencer
