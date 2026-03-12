// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerEditorViewModelImpl.h"

#include "Filters/FilterConfigIdentifiers.h"
#include "Filters/ViewModels/Linking/LinkedFilterFactoryViewModel.h"
#include "Filters/ViewModels/Linking/LinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/MakeLinkedFilterViewModelArgs.h"
#include "LinkedFilteringMediator.h"
#include "Sequencer.h"

namespace UE::Sequencer
{
FSequencerEditorViewModelImpl::FSequencerEditorViewModelImpl(
	TSharedRef<ISequencer> InSequencer, const FSequencerHostCapabilities& InHostCapabilities
	)
	: FSequencerEditorViewModel(InSequencer, InHostCapabilities)
{}

void FSequencerEditorViewModelImpl::InitializeEditorImpl()
{
	Super::InitializeEditorImpl();
	
	InitLinkedFiltering();
}

void FSequencerEditorViewModelImpl::InitLinkedFiltering()
{
	const TSharedPtr<FSequencer> Sequencer = GetSequencerImpl();
	
	// TODO UE-362151: Implement data migration.
	// Before linked filtering, the filter state was saved into the section string "*SequencerSettings->GetName()", e.g. "LevelSequencerEditor".
	// Going forward, we can separate linked and instanced, e.g. ""LevelSequencerEditor.Linked", "LevelSequencerEditor.MainInstance", respectively.
	// For now, filtering will default to linked mode. For linked mode, we specify no sub-identifier: that causes FSequencerFilterBar to continue 
	// using the old config entry, which would be SequencerSettings->GetName(), e.g. "LevelSequencerEditor".
	const TCHAR* ConfigId = ConfigIds::LinkedConfigSubId;
	// Linked filter state should be affected by the USequencerSettings::bIncludePinnedInFilter setting.
	constexpr EFilterFlags LinkedFilterFlags = EFilterFlags::PinnedItemsCanSkipFiltering;
	
	LinkedFilterFactory = MakeShared<FLinkedFilterFactoryViewModel>(
		*Sequencer,
		MakeShared<FSequencerFilterBar>(FFilterBarInitArgs(*Sequencer, ConfigId, LinkedFilterFlags)),
		Sequencer->GetNodeTree()->GetFilterEvaluator()
		);
	
	// The unlinked filter state for the Outliner should also be affected by the USequencerSettings::bIncludePinnedInFilter setting.
	constexpr EFilterFlags UnlinkedFilterFlags = EFilterFlags::PinnedItemsCanSkipFiltering;
	SequenceFilterInstanceViewModel = LinkedFilterFactory->MakeFilteringModelImpl(
		FMakeLinkedFilterViewModelArgs(ConfigIds::Sequencer_InstancedConfigSubId, UnlinkedFilterFlags)
		);
	FilterMediator = MakeShared<FLinkedFilteringMediator>(Sequencer, SequenceFilterInstanceViewModel.ToSharedRef());
}
}
