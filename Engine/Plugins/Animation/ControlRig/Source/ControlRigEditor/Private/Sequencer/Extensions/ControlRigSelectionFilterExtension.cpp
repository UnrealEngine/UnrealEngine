// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSelectionFilterExtension.h"

#include "Filters/Filters/SequencerTrackFilter_Selected.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/CategoryModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/ViewModels/TrackRowModel.h"
#include "MVVM/ViewModels/ViewModelIterators.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"

namespace UE::ControlRig::SelectionFilterDetail
{
using EBreakBehavior = UControlRigSelectionFilterExtension::EBreakBehavior;

/** 
 * Finds the parent FViewModel that corresponds to a control rig control. 
 * Example: FCA423F84BEA6F02DC2C9DB0E3CA9B50.MovieSceneControlRigParameterTrack_1.MovieSceneControlRigParameterTrack.upperarm_r_fk_ctrl.upperarm_r_fk_ctrl.Location.X
 * Output: FCA423F84BEA6F02DC2C9DB0E3CA9B50.MovieSceneControlRigParameterTrack_1.MovieSceneControlRigParameterTrack.upperarm_r_fk_ctrl 
 */
static Sequencer::FViewModelPtr GetParentControlRigTrack(
	const Sequencer::FViewModelPtr& InSelected, TArray<Sequencer::FViewModelPtr>& InAlreadyVisited
	)
{
	using namespace UE::Sequencer;
	
	FViewModelPtr Last = nullptr;
	for (const FViewModelPtr& Current : FParentModelIterator(InSelected, true))
	{
		// This is an optimization to avoid reiterating the subhierarchy in case the user has selected e.g. "Location.X" and "Location.Y".
		if (InAlreadyVisited.Contains(Current))
		{
			return nullptr;
		}
		InAlreadyVisited.Add(Current);
		
		if (TViewModelPtr<FTrackRowModel> ControlRig = Current.ImplicitCast())
		{
			return Last;
		}
		
		Last = Current;
	}
	
	return nullptr;
}

static bool IsUnderControlRigTrack(const Sequencer::FViewModelPtr& InSelected)
{
	using namespace UE::Sequencer;
	
	for (const FViewModelPtr& Current : FParentModelIterator(InSelected, true))
	{
		const TViewModelPtr<FTrackModel> TrackModel = CastViewModel<FTrackModel>(Current);
		UMovieSceneControlRigParameterTrack* ControlRigTrack = TrackModel ? Cast<UMovieSceneControlRigParameterTrack>(TrackModel->GetTrack()) : nullptr;
		if (ControlRigTrack)
		{
			return true;
		}
	}
	return false;
}

/** 
 * If InSelected is under any FViewModel representing a control, invoke InCallback with all of children of that control.
 * 
 * For example, if "Dragon.ChestCtrl.Location.X" is selected, then invoke with "Dragon.ChestCtrl.Location.Y", "Dragon.ChestCtrl.Rotation.X", etc.
 * Invokes nothing if "Dragon.ChestCtrl" or above is selected.
 */
static void FindControlRigTrackAndEnumerateChildren(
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
	
	// Skip things that have nothing to do with control rig.
	if (!IsUnderControlRigTrack(InSelected))
	{
		return;
	}
	
	const FViewModelPtr ControlRigParent = GetParentControlRigTrack(InSelected, InAlreadyVisited);
	if (!ControlRigParent)
	{
		return;
	}
			
	for (const FViewModelPtr& Child : FParentFirstChildIterator(ControlRigParent))
	{
		if (InCallback(Child) == EBreakBehavior::Break)
		{
			return;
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
		FindControlRigTrackAndEnumerateChildren(Selected, InCallback, AllReadyVisited);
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
