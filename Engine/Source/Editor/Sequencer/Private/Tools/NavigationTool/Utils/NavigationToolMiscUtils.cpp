// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationToolMiscUtils.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "MovieScene.h"
#include "MVVM/ObjectBindingModelStorageExtension.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/ObjectBindingModel.h"
#include "MVVM/Views/SOutlinerView.h"
#include "Sections/MovieSceneSubSection.h"
#include "SSequencer.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolBinding.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/Items/NavigationToolTrack.h"
#include "UObject/Package.h"

namespace UE::Sequencer::NavigationTool
{

FSourceControlStatePtr FindSourceControlState(UPackage* const InPackage)
{
	if (!IsValid(InPackage))
	{
		return nullptr;
	}

	ISourceControlModule& SourceControlModule = ISourceControlModule::Get();
	if (!SourceControlModule.IsEnabled())
	{
		return nullptr;
	}

	ISourceControlProvider& SourceControlProvider = SourceControlModule.GetProvider();
	if (!SourceControlProvider.IsAvailable())
	{
		return nullptr;
	}

	return SourceControlProvider.GetState(InPackage, EStateCacheUsage::Use);
}

const FSlateBrush* FindSourceControlStatusBrush(UPackage* const InPackage)
{
	if (const FSourceControlStatePtr SourceControlState = FindSourceControlState(InPackage))
	{
		const FSlateIcon Icon = SourceControlState->GetIcon();
		if (Icon.IsSet())
		{
			return Icon.GetIcon();
		}
	}
	return nullptr;
}

FText FindSourceControlStatusText(UPackage* const InPackage)
{
	if (const FSourceControlStatePtr SourceControlState = FindSourceControlState(InPackage))
	{
		return SourceControlState->GetDisplayTooltip();
	}
	return FText::GetEmpty();
}

TSharedPtr<SOutlinerView> GetOutlinerViewWidget(const ISequencer& InSequencer)
{
	const TSharedPtr<SSequencer> SequencerWidget = StaticCastSharedRef<SSequencer>(InSequencer.GetSequencerWidget());
	return SequencerWidget.IsValid() ? SequencerWidget->GetTreeView() : nullptr;
}

void FocusSequence(const INavigationTool& InTool, UMovieSceneSequence& InSequence)
{
	const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	if (Sequencer->GetRootMovieSceneSequence() == &InSequence)
	{
		Sequencer->ResetToNewRootSequence(InSequence);
		return;
	}

	if (Sequencer->GetFocusedMovieSceneSequence() == &InSequence)
	{
		return;
	}

	FMovieSceneEvaluationState* const EvaluationState = Sequencer->GetEvaluationState();
	if (!EvaluationState)
	{
		return;
	}

	FMovieSceneSequenceIDRef SequenceID = EvaluationState->FindSequenceId(&InSequence);
	UMovieSceneSubSection* const SubSection = Sequencer->FindSubSection(SequenceID);
	if (!IsValid(SubSection))
	{
		return;
	}

	Sequencer->FocusSequenceInstance(*SubSection);
}

void FocusSequence(const INavigationTool& InTool
	, UMovieSceneSequence& InSequence
	, const FNavigationToolSequence& InSequenceItem)
{
	FocusSequence(InTool, InSequence);

	if (const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer())
	{
		UMovieSceneSubSection* const SubSection = InSequenceItem.GetSubSection();
		if (IsValid(SubSection))
		{
			Sequencer->EmptySelection();
			Sequencer->SelectSection(SubSection);
		}
	}
}

void FocusSequence(const INavigationTool& InTool
	, UMovieSceneSequence& InSequence
	, const FNavigationToolTrack& InTrackItem)
{
	FocusSequence(InTool, InSequence);

	if (const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer())
	{
		UMovieSceneTrack* const Track = InTrackItem.GetTrack();
		if (IsValid(Track))
		{
			Sequencer->EmptySelection();
			Sequencer->SelectTrack(Track);

			if (const TSharedPtr<SOutlinerView> OutlinerView = GetOutlinerViewWidget(*Sequencer))
			{
				if (const TViewModelPtr<FTrackModel> TrackViewModel = InTrackItem.GetViewModel())
				{
					OutlinerView->ExpandCollapseNode(TrackViewModel, true, ETreeRecursion::NonRecursive);
					OutlinerView->RequestScrollIntoView(TrackViewModel);
				}
			}
		}
	}
}

void FocusSequence(const INavigationTool& InTool
	, UMovieSceneSequence& InSequence
	, const FNavigationToolBinding& InBindingItem)
{
	FocusSequence(InTool, InSequence);

	if (const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer())
	{
		SelectSequencerBindingTrack(*Sequencer, InBindingItem.GetBinding().GetObjectGuid());

		if (const TSharedPtr<SOutlinerView> OutlinerView = GetOutlinerViewWidget(*Sequencer))
		{
			if (const TViewModelPtr<FObjectBindingModel> ObjectBindingViewModel = InBindingItem.GetViewModel())
			{
				OutlinerView->ExpandCollapseNode(ObjectBindingViewModel, true, ETreeRecursion::NonRecursive);
				OutlinerView->RequestScrollIntoView(ObjectBindingViewModel);
			}
		}
	}
}

void SelectSequencerBindingTrack(const ISequencer& InSequencer, const FGuid& InObjectId)
{
	const TSharedPtr<FSequencerEditorViewModel> ViewModel = InSequencer.GetViewModel();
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

	const FObjectBindingModelStorageExtension* const ObjectBindingStorage = RootViewModel->CastDynamic<FObjectBindingModelStorageExtension>();
	if (!ObjectBindingStorage)
	{
		return;
	}

	const TSharedPtr<FObjectBindingModel> ObjectBindingModel = ObjectBindingStorage->FindModelForObjectBinding(InObjectId);
	if (!ObjectBindingModel.IsValid())
	{
		return;
	}

	Selection->Empty();
	Selection->Outliner.Select(ObjectBindingModel);
}

void FocusSequence(const INavigationTool& InTool
	, UMovieSceneSequence& InSequence
	, const FMovieSceneMarkedFrame& InMarkedFrame)
{
	FocusSequence(InTool, InSequence);

	if (const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer())
	{
		Sequencer->SetGlobalTime(InMarkedFrame.FrameNumber);
	}
}

void FocusItemInSequencer(const INavigationTool& InTool, const FNavigationToolItemPtr& InItem)
{
	if (const FNavigationToolSequence* const SequenceItem = InItem->CastTo<FNavigationToolSequence>())
	{
		UMovieSceneSequence* const ParentSequence = SequenceItem->GetSequence();
		if (IsValid(ParentSequence))
		{
			FocusSequence(InTool, *ParentSequence);
		}
	}
	else if (const FNavigationToolTrack* const TrackItem = InItem->CastTo<FNavigationToolTrack>())
	{
		UMovieSceneSequence* const Sequence = TrackItem->GetSequence();
		if (IsValid(Sequence))
		{
			FocusSequence(InTool, *Sequence, *TrackItem);
		}
	}
	else if (const FNavigationToolBinding* const BindingItem = InItem->CastTo<FNavigationToolBinding>())
	{
		UMovieSceneSequence* const Sequence = BindingItem->GetSequence();
		if (IsValid(Sequence))
		{
			FocusSequence(InTool, *Sequence, *BindingItem);
		}
	}
}

FMovieSceneSequenceID ResolveSequenceID(const ISequencer& InSequencer, UMovieSceneSequence* const InSequence)
{
	if (FMovieSceneEvaluationState* const EvaluationState = InSequencer.GetSharedPlaybackState()->FindCapability<FMovieSceneEvaluationState>())
	{
		return EvaluationState->FindSequenceId(InSequence);
	}
	return FMovieSceneSequenceID();
}

TArrayView<TWeakObjectPtr<>> ResolveBoundObjects(const ISequencer& InSequencer
	, UMovieSceneSequence* const InSequence, const FGuid& InBindingId)
{
	const TSharedRef<const MovieScene::FSharedPlaybackState> SharedPlaybackState = InSequencer.GetSharedPlaybackState();

	if (FMovieSceneEvaluationState* const EvaluationState = SharedPlaybackState->FindCapability<FMovieSceneEvaluationState>())
	{
		FMovieSceneSequenceIDRef SequenceID = EvaluationState->FindSequenceId(InSequence);
		return EvaluationState->FindBoundObjects(InBindingId, SequenceID, SharedPlaybackState);
	}

	return TArrayView<TWeakObjectPtr<>>();
}

}
