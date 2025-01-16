// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/MVC/Models/CurveTweenModel.h"

#include "Math/CurveBlending.h"
#include "Math/Abstraction/ITweenFunction.h"

namespace UE::TweeningUtilsEditor
{
FCurveTweenModel::FCurveTweenModel(TWeakPtr<FCurveEditor> InWeakCurveEditor, const TSharedRef<ITweenFunction>& InTweenFunction)
	: FFunctionBasedTweenModel(InTweenFunction)
	, WeakCurveEditor(InWeakCurveEditor)
{}

bool FCurveTweenModel::HasAnythingToBlend() const
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	return CurveEditor && !CurveEditor->GetSelection().IsEmpty();
}

void FCurveTweenModel::StartBlendOperation()
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	ContiguousKeySelection = CurveEditor ? FContiguousKeyMapping(*CurveEditor) : FContiguousKeyMapping{};
}

void FCurveTweenModel::StopBlendOperation()
{
	ContiguousKeySelection.KeyMap.Empty(
		ContiguousKeySelection.KeyMap.Num()
		);
}

void FCurveTweenModel::BlendValues(float InNormalizedValue)
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	if (!CurveEditor)
	{
		return;
	}

	const float ScaledBlendValue = ScaleBlendValue(InNormalizedValue); 
	TweeningUtilsEditor::BlendCurves(ScaledBlendValue, *CurveEditor, ContiguousKeySelection, [this](const FKeyBlendInfo& InBlendInfo)
	{
		return GetTweenFunction()->Blend(InBlendInfo);
	});
}
}
