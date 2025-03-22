// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "MVVM/ObjectBindingModelStorageExtension.h"
#include "MVVM/SectionModelStorageExtension.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/TrackModelStorageExtension.h"
#include "MVVM/Views/SOutlinerView.h"
#include "Sequencer.h"
#include "SSequencer.h"

namespace UE::Sequencer::NavigationTool
{
using namespace UE::Sequencer;

FNavigationToolScopedSelection::FNavigationToolScopedSelection(ISequencer& InSequencer
	, ENavigationToolScopedSelectionPurpose InPurpose)
	: Sequencer(InSequencer)
	, Purpose(InPurpose)
{
}

FNavigationToolScopedSelection::~FNavigationToolScopedSelection()
{
	if (Purpose == ENavigationToolScopedSelectionPurpose::Sync)
	{
		SyncSelections();
	}
}

void FNavigationToolScopedSelection::Select(const FGuid& InObjectGuid)
{
	if (!ensureMsgf(Purpose == ENavigationToolScopedSelectionPurpose::Sync
		, TEXT("Scope is trying to Select, but it's not a Sync Scope.")))
	{
		return;
	}

	if (!InObjectGuid.IsValid())
	{
		return;
	}

	const UObject* const SpawnedObject = Sequencer.FindSpawnedObjectOrTemplate(InObjectGuid);

	bool bIsAlreadyInSet = false;
	ObjectsSet.Add(SpawnedObject, &bIsAlreadyInSet);
	if (bIsAlreadyInSet)
	{
		return;
	}

	SelectedObjectGuids.Add(InObjectGuid);
}

void FNavigationToolScopedSelection::Select(UMovieSceneSection* const InSection)
{
	if (!ensureMsgf(Purpose == ENavigationToolScopedSelectionPurpose::Sync
		, TEXT("Scope is trying to Select, but it's not a Sync Scope.")))
	{
		return;
	}

	if (!IsValid(InSection))
	{
		return;
	}

	bool bIsAlreadyInSet = false;
	ObjectsSet.Add(InSection, &bIsAlreadyInSet);
	if (bIsAlreadyInSet)
	{
		return;
	}

	SelectedSections.Add(InSection);
}

void FNavigationToolScopedSelection::Select(UMovieSceneTrack* const InTrack)
{
	if (!ensureMsgf(Purpose == ENavigationToolScopedSelectionPurpose::Sync
		, TEXT("Scope is trying to Select, but it's not a Sync Scope.")))
	{
		return;
	}

	if (!IsValid(InTrack))
	{
		return;
	}

	bool bIsAlreadyInSet = false;
	ObjectsSet.Add(InTrack, &bIsAlreadyInSet);
	if (bIsAlreadyInSet)
	{
		return;
	}

	SelectedTracks.Add(InTrack);
}

bool FNavigationToolScopedSelection::IsSelected(const UObject* const InObject) const
{
	return ObjectsSet.Contains(InObject);
}

bool FNavigationToolScopedSelection::IsSelected(const FGuid& InObjectGuid) const
{
	return SelectedObjectGuids.Contains(InObjectGuid);
}

bool FNavigationToolScopedSelection::IsSelected(UMovieSceneSection* const InSection) const
{
	return SelectedSections.Contains(InSection);
}

bool FNavigationToolScopedSelection::IsSelected(UMovieSceneTrack* const InTrack) const
{
	return SelectedTracks.Contains(InTrack);
}

void FNavigationToolScopedSelection::SyncSelections()
{
	const TSharedPtr<FSequencerEditorViewModel> ViewModel = Sequencer.GetViewModel();
	if (!ViewModel.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencerSelection> Selection = ViewModel->GetSelection();
	if (!Selection.IsValid())
	{
		return;
	}

	const FViewModelPtr RootViewModel = ViewModel->GetRootModel();
	if (!Selection.IsValid())
	{
		return;
	}

	const TSharedPtr<SSequencer> SequencerWidget = StaticCastSharedRef<SSequencer>(Sequencer.GetSequencerWidget());
	const TSharedPtr<SOutlinerView> SequencerOutlinerView = SequencerWidget.IsValid() ? SequencerWidget->GetTreeView() : nullptr;

	Sequencer.EmptySelection();

	for (const FGuid& ObjectGuid : SelectedObjectGuids)
	{
		if (FObjectBindingModelStorageExtension* const ObjectBindingModelStorage = RootViewModel->CastDynamic<FObjectBindingModelStorageExtension>())
		{
			if (const TSharedPtr<FObjectBindingModel> ObjectBindingModel = ObjectBindingModelStorage->FindModelForObjectBinding(ObjectGuid))
			{
				Selection->Outliner.Select(ObjectBindingModel);

				if (SequencerOutlinerView.IsValid())
				{
					SequencerOutlinerView->ExpandCollapseNode(ObjectBindingModel, true, ETreeRecursion::NonRecursive);
					SequencerOutlinerView->RequestScrollIntoView(ObjectBindingModel);
				}
			}
		}
	}

	for (UMovieSceneSection* const Section : SelectedSections)
	{
		if (FSectionModelStorageExtension* const SectionModelStorage = RootViewModel->CastDynamic<FSectionModelStorageExtension>())
		{
			if (const TSharedPtr<FSectionModel> SectionModel = SectionModelStorage->FindModelForSection(Section))
			{
				Selection->TrackArea.Select(SectionModel);

				if (const TViewModelPtr<IOutlinerExtension> LinkedOutlinerItem = SectionModel->GetLinkedOutlinerItem())
				{
					if (SequencerOutlinerView.IsValid())
					{
						SequencerOutlinerView->ExpandCollapseNode(LinkedOutlinerItem, true, ETreeRecursion::NonRecursive);
						SequencerOutlinerView->RequestScrollIntoView(LinkedOutlinerItem);
					}
				}
			}
		}
	}

	for (UMovieSceneTrack* const Track : SelectedTracks)
	{
		if (FTrackModelStorageExtension* const TrackModelStorage = RootViewModel->CastDynamic<FTrackModelStorageExtension>())
		{
			if (const TSharedPtr<FTrackModel> TrackModel = TrackModelStorage->FindModelForTrack(Track))
			{
				Selection->TrackArea.Select(TrackModel);

				if (SequencerOutlinerView.IsValid())
				{
					SequencerOutlinerView->ExpandCollapseNode(TrackModel, true, ETreeRecursion::NonRecursive);
					SequencerOutlinerView->RequestScrollIntoView(TrackModel);
				}
			}
		}
	}
}

ISequencer& FNavigationToolScopedSelection::GetSequencer() const
{
	return Sequencer;
}

}
