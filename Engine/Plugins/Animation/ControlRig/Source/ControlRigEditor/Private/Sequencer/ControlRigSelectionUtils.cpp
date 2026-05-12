// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSelectionUtils.h"

#include "AnimDetails/AnimDetailsProxyManager.h"
#include "AnimDetails/AnimDetailsSelection.h"
#include "EditMode/ControlRigEditMode.h"
#include "ISequencer.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/CategoryModel.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/ViewModels/ViewModelIterators.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"

namespace UE::ControlRig
{

bool IsAnimDetailsChangingSelection(FControlRigEditMode& InControlMode)
{
	UAnimDetailsProxyManager* DetailsProxyManager = InControlMode.GetAnimDetailsProxyManager();
	
	UAnimDetailsSelection* DetailsSelection = DetailsProxyManager ? DetailsProxyManager->GetAnimDetailsSelection() : nullptr;
	const bool bIsDetailsChangingSelection = DetailsSelection && DetailsSelection->IsAnimLayersChangingSelection();
	
	return bIsDetailsChangingSelection;
}

static void EnumerateSiblingsIfUnderControlRigTrack(const Sequencer::FViewModelPtr& InSelected
	, TFunctionRef<bool(const Sequencer::FViewModelPtr&)> InCallback
	, TArray<Sequencer::FViewModelPtr>& InOutAlreadyVisited)
{
	using namespace UE::Sequencer;

	// Skip if "Dragon.ChestCtrl" was selected. If "Dragon.ChestCtrl.Location.X" was selected, proceed.
	const bool bIsUnderControl = CastViewModel<FChannelGroupModel>(InSelected) != nullptr
		|| CastViewModel<FChannelModel>(InSelected) != nullptr;
	if (!bIsUnderControl)
	{
		return;
	}

	for (const FViewModelPtr& Current : FParentModelIterator(InSelected, true))
	{
		// This avoids reiterating the same subhierarchy when siblings such as "Location.X" and "Location.Y" are both selected.
		if (InOutAlreadyVisited.Contains(Current))
		{
			return;
		}
		InOutAlreadyVisited.Add(Current);

		const FViewModelPtr Parent = Current->GetParent();
		const TViewModelPtr<FTrackModel> TrackModel = CastViewModel<FTrackModel>(Parent);
		if (!TrackModel.IsValid())
		{
			continue;
		}

		UMovieSceneControlRigParameterTrack* const ControlRigTrack = Cast<UMovieSceneControlRigParameterTrack>(TrackModel->GetTrack());
		if (!ControlRigTrack)
		{
			continue;
		}

		for (const FViewModelPtr& Child : FParentFirstChildIterator(Current))
		{
			if (!InCallback(Child))
			{
				return;
			}
		}
	}
}

void EnumerateParentControlChildren(const ISequencer& InSequencer
	, TFunctionRef<bool(const Sequencer::FViewModelPtr&)> InCallback)
{
	using namespace UE::Sequencer;

	const TSharedPtr<FSequencerEditorViewModel> ViewModel = InSequencer.GetViewModel();
	if (!ViewModel.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencerSelection> SequencerSelection = ViewModel->GetSelection();
	if (!SequencerSelection.IsValid())
	{
		return;
	}

	TArray<FViewModelPtr> AlreadyVisited;
	for (const FViewModelPtr& Selected : SequencerSelection->Outliner)
	{
		EnumerateSiblingsIfUnderControlRigTrack(Selected, InCallback, AlreadyVisited);
	}
}

} // namespace UE::ControlRig
