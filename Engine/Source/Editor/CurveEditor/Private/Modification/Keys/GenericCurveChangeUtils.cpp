// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modification/Keys/GenericCurveChangeUtils.h"

#include "CurveAttributeChangeUtils.h"
#include "CurveEditor.h"
#include "CurveEditorTrace.h"
#include "KeyAttributeChangeUtils.h"
#include "KeyExistenceUtils.h"
#include "Modification/Keys/Data/GenericCurveChangeData.h"
#include "Modification/Keys/MoveKeysChangeUtils.h"

namespace UE::CurveEditor::GenericCurveChange
{
void ApplyChange(
	const TMap<FCurveModelID, TUniquePtr<FCurveModel>>& InCurves, const FGenericCurveChangeData& InDeltaChange, const double InCurrentSliderPos
	)
{
	SCOPED_CURVE_EDITOR_TRACE(ApplyGenericChange);
	KeyRemoval::ApplyChange(InCurves, InDeltaChange.RemoveKeysData, InCurrentSliderPos);
	KeyInsertion::ApplyChange(InCurves, InDeltaChange.AddKeysData);
	MoveKeys::ApplyChange(InCurves, InDeltaChange.MoveKeysData);
	KeyAttributes::ApplyChange(InCurves, InDeltaChange.KeyAttributeData);
	CurveAttributes::ApplyChange(InCurves, InDeltaChange.CurveAttributeData);
}

void RevertChange(
	const TMap<FCurveModelID, TUniquePtr<FCurveModel>>& InCurves, const FGenericCurveChangeData& InDeltaChange, const double InCurrentSliderPos
	)
{
	SCOPED_CURVE_EDITOR_TRACE(RevertGenericChange);
	KeyInsertion::RevertChange(InCurves, InDeltaChange.AddKeysData, InCurrentSliderPos);
	KeyRemoval::RevertChange(InCurves, InDeltaChange.RemoveKeysData);
	MoveKeys::RevertChange(InCurves, InDeltaChange.MoveKeysData);
	KeyAttributes::RevertChange(InCurves, InDeltaChange.KeyAttributeData);
	CurveAttributes::RevertChange(InCurves, InDeltaChange.CurveAttributeData);
}

void ApplyChange(const FCurveEditor& InCurveEditor, const FGenericCurveChangeData& InDeltaChange)
{
	const TSharedPtr<ITimeSliderController> TimeController = InCurveEditor.GetTimeSliderController();
	const double CurrentTime = TimeController
		? TimeController->GetTickResolution().AsSeconds(TimeController->GetScrubPosition())
		: 0.0;
	ApplyChange(InCurveEditor.GetCurves(), InDeltaChange, CurrentTime);
}
	
void RevertChange(const FCurveEditor& InCurveEditor, const FGenericCurveChangeData& InDeltaChange)
{
	const TSharedPtr<ITimeSliderController> TimeController = InCurveEditor.GetTimeSliderController();
	const double CurrentTime = TimeController
		? TimeController->GetTickResolution().AsSeconds(TimeController->GetScrubPosition())
		: 0.0;
	RevertChange(InCurveEditor.GetCurves(), InDeltaChange, CurrentTime);
}
}
