// Copyright Epic Games, Inc. All Rights Reserved.

#include "EaseCurveToolUtils.h"
#include "CurveEditorSelection.h"
#include "MVVM/CurveEditorExtension.h"
#include "MVVM/ViewModelPtr.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"

namespace UE::EaseCurveTool
{

UEaseCurveLibrary* GetToolPresetLibrary(const TWeakPtr<FEaseCurveTool>& InWeakTool)
{
	if (const TSharedPtr<FEaseCurveTool> Tool = InWeakTool.Pin())
	{
		return Tool->GetPresetLibrary();
	}
	return nullptr;
}

bool CompareCurveEditorSelections(const FCurveEditorSelection& InSelectionA, const FCurveEditorSelection& InSelectionB)
{
	const TMap<FCurveModelID, FKeyHandleSet> SelectionMapA = InSelectionA.GetAll();
	const TMap<FCurveModelID, FKeyHandleSet> SelectionMapB = InSelectionB.GetAll();

	if (SelectionMapA.Num() != SelectionMapB.Num())
	{
		return false;
	}

	for (const TPair<FCurveModelID, FKeyHandleSet>& PairA : SelectionMapA)
	{
		const FKeyHandleSet* const KeySetB = SelectionMapB.Find(PairA.Key);
		if (!KeySetB || KeySetB->Num() != PairA.Value.Num())
		{
			return false;
		}

		for (const FKeyHandle& KeyHandle : PairA.Value.AsArray())
		{
			if (!KeySetB->Contains(KeyHandle, ECurvePointType::Key))
			{
				return false;
			}
		}
	}

	return true;
}

TSharedPtr<FCurveEditor> GetCurveEditorFromSequencer(const TSharedRef<ISequencer>& InSequencer)
{
	using namespace Sequencer;

	if (const TSharedPtr<FSequencerEditorViewModel> ViewModel = InSequencer->GetViewModel())
	{
		if (const FViewModelPtr RootModel = ViewModel->GetRootModel())
		{
			if (FCurveEditorExtension* const CurveEditorExtension = ViewModel->CastDynamic<FCurveEditorExtension>())
			{
				return CurveEditorExtension->GetCurveEditor();
			}
		}
	}

	return nullptr;
}

} // namespace UE::EaseCurveTool
