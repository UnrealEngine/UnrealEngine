// Copyright Epic Games, Inc. All Rights Reserved.

#include "KeyInsertingTweenModel.h"

#include "CurveEditor.h"
#include "Math/CurveBlending.h"
#include "Math/Abstraction/ITweenFunction.h"

namespace UE::CurveEditorTools
{
FKeyInsertingTweenModel::FKeyInsertingTweenModel(
	TWeakPtr<FCurveEditor> InWeakCurveEditor, const TSharedRef<TweeningUtilsEditor::ITweenFunction>& InInitialFunction
	)
	: FCurveTweenModel(MoveTemp(InWeakCurveEditor), InInitialFunction)
{}

void FKeyInsertingTweenModel::StartBlendOperation()
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	if (!ensure(CurveEditor))
	{
		return;
	}

	// Not all curve editors have a time slider controller
	const TSharedPtr<ITimeSliderController> TimeSliderController = CurveEditor->GetTimeSliderController();
	if (!TimeSliderController)
	{
		return;
	}
	
	const double ScrubTime = TimeSliderController->GetTickResolution().AsSeconds(TimeSliderController->GetScrubPosition());
	for (const TTuple<FCurveEditorTreeItemID, ECurveEditorTreeSelectionState>& Pair : CurveEditor->GetTreeSelection())
	{
		if (Pair.Value == ECurveEditorTreeSelectionState::None)
		{
			continue;
		}
		
		const FCurveEditorTreeItem& TreeItem = CurveEditor->GetTreeItem(Pair.Key);
		for (const FCurveModelID& CurveModelID : TreeItem.GetCurves())
		{
			FCurveModel* CurveModel = CurveEditor->FindCurve(CurveModelID);
			if (!CurveModel)
			{
				return;
			}

			double ValueAtScrubTime;
			if (!CurveModel->Evaluate(ScrubTime, ValueAtScrubTime))
			{
				continue;
			}

			// Try to insert the key with similar interpolation modes as its neighbours
			FKeyAttributes KeyAttributes;
			const TPair<ERichCurveInterpMode, ERichCurveTangentMode> Modes = CurveModel->GetInterpolationMode(ScrubTime, RCIM_Cubic, RCTM_SmartAuto);
			KeyAttributes.SetInterpMode(Modes.Key);
			KeyAttributes.SetTangentMode(Modes.Value);

			const TOptional<FKeyHandle> KeyHandle = CurveModel->AddKey({ ScrubTime, ValueAtScrubTime }, KeyAttributes);
			if (!KeyHandle)
			{
				continue;
			}

			// This will make Blend function blend the key we just inserted
			ContiguousKeySelection.Append(*CurveEditor, CurveModelID, { *KeyHandle });
		}
	}
}
}
