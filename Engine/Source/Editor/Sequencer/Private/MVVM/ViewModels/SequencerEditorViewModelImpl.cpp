// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerEditorViewModelImpl.h"

#include "Filters/ViewModels/Linking/LinkedFilterFactoryViewModel.h"
#include "Filters/ViewModels/Linking/LinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/MakeLinkedFilterViewModelArgs.h"
#include "LinkedFilteringMediator.h"
#include "Sequencer.h"

namespace UE::Sequencer
{
/** Sub-identifier used for saving filter states to config for the linked FSequencerFilterBar. */
const TCHAR* LinkedConfigSubId = TEXT(""); // TODO UE-362151: For now empty so we load using the old config entry, see below.
/** Sub-identifier used for saving filter states to config for the instanced FSequencerFilterBar displayed in SSequencer. */
const TCHAR* InstancedConfigSubId = TEXT("MainInstance"); 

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
	const TCHAR* ConfigId = LinkedConfigSubId;
	LinkedFilterFactory = MakeShared<FLinkedFilterFactoryViewModel>(
		*Sequencer,
		MakeShared<FSequencerFilterBar>(*Sequencer, ConfigId),
		Sequencer->GetNodeTree()->GetFilterEvaluator()
		);
	
	SequenceFilterInstanceViewModel = LinkedFilterFactory->MakeFilteringModelImpl(
		FMakeLinkedFilterViewModelArgs(InstancedConfigSubId)
		);
	FilterMediator = MakeShared<FLinkedFilteringMediator>(SequenceFilterInstanceViewModel.ToSharedRef());
}
}
