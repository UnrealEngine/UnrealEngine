// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSelectionFilterExtension.h"

#include "Filters/Filters/SequencerTrackFilter_Selected.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/CategoryModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/ViewModels/ViewModelIterators.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"

namespace UE::ControlRig::SelectionFilterDetail
{
	using EBreakBehavior = UControlRigSelectionFilterExtension::EBreakBehavior;

	/**
	 * If InSelected is under any FViewModel representing a control, invoke InCallback with all of children of that control.
	 *
	 * For example, if "Dragon.ChestCtrl.Location.X" is selected, then invoke with "Dragon.ChestCtrl.Location.Y", "Dragon.ChestCtrl.Rotation.X", etc.
	 * Invokes nothing if "Dragon.ChestCtrl" or above is selected.
	 */
	static void EnumerateSiblingsIfUnderControlRigTrack(
		const Sequencer::FViewModelPtr& InSelected,
		TFunctionRef<EBreakBehavior(const Sequencer::FViewModelPtr&)> InCallback,
		TArray<Sequencer::FViewModelPtr>& InAlreadyVisited
	)
	{
		using namespace UE::Sequencer;
		// Skip if "Dragon.ChestCtrl" was selected. If "Dragon.Chest.Control.Foo" was selected, proceed.
		const bool bIsUnderControl = CastViewModel<FChannelGroupModel>(InSelected) != nullptr
			|| CastViewModel<FChannelModel>(InSelected) != nullptr;
		if (!bIsUnderControl)
		{
			return;
		}

		for (const FViewModelPtr& Current : FParentModelIterator(InSelected, true))
		{
			// This is an optimization to avoid reiterating the subhierarchy in case the user has selected e.g. "Location.X" and "Location.Y".
			if (InAlreadyVisited.Contains(Current))
			{
				return;
			}
			InAlreadyVisited.Add(Current);

			const FViewModelPtr Parent = Current->GetParent();
			const TViewModelPtr<FTrackModel> TrackModel = CastViewModel<FTrackModel>(Parent);
			if (!TrackModel)
			{
				continue;
			}

			UMovieSceneControlRigParameterTrack* ControlRigTrack = Cast<UMovieSceneControlRigParameterTrack>(TrackModel->GetTrack());
			if (!ControlRigTrack)
			{
				continue;
			}

			for (const FViewModelPtr& Child : FParentFirstChildIterator(Current))
			{
				if (InCallback(Child) == EBreakBehavior::Break)
				{
					return;
				}
			}
		}
	}

	static void EnumerateParentControlChildren(
		const ISequencer& InSequencer,
		TFunctionRef<EBreakBehavior(const Sequencer::FViewModelPtr&)> InCallback
	)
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

		TArray<FViewModelPtr> AllReadyVisited;
		for (const FViewModelPtr& Selected : SequencerSelection->Outliner)
		{
			EnumerateSiblingsIfUnderControlRigTrack(Selected, InCallback, AllReadyVisited);
		}
	}
}

void UControlRigSelectionFilterExtension::EnumerateViewModelsConsideredAsSelected(
	const FSequencerTrackFilter_Selected& InFilter,
	TFunctionRef<EBreakBehavior(const UE::Sequencer::FViewModelPtr&)> InCallback
)
{
	using namespace UE::ControlRig::SelectionFilterDetail;

	// E.g. if "Dragon.ChestCtrl.Location.X" is selected, then also show the other child properties: Location, Rotation, etc.
	EnumerateParentControlChildren(InFilter.GetSequencer(), InCallback);
}
