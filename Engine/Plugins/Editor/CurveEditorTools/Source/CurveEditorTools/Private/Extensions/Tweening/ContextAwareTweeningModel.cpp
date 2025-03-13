// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContextAwareTweeningModel.h"

#include "KeyInsertingTweenModel.h"

namespace UE::CurveEditorTools
{
FContextAwareTweeningModel::FContextAwareTweeningModel(TWeakPtr<FCurveEditor> InWeakCurveEditor, TweeningUtilsEditor::EBlendFunction InBlendFunction)
	: CurveEditor(InWeakCurveEditor)
	, SelectionBasedModel(InWeakCurveEditor, InBlendFunction)
	, NoKeySelectionModel(MakeShared<FKeyInsertingTweenModel>(InWeakCurveEditor, InBlendFunction))
{}

void FContextAwareTweeningModel::SetScaleMode(TweeningUtilsEditor::ETweenScaleMode InMode)
{
	Super::SetScaleMode(InMode);
	SelectionBasedModel.SetScaleMode(InMode);
	if (NoKeySelectionModel)
	{
		NoKeySelectionModel->SetScaleMode(InMode);
	}
}

void FContextAwareTweeningModel::StartBlendOperation()
{
	AccessCurrentModel([this](FTweenModel& Model)
	{
		Model.StartBlendOperation();
	});
}

void FContextAwareTweeningModel::StopBlendOperation()
{
	AccessCurrentModel([](FTweenModel& Model)
	{
		Model.StopBlendOperation();
	});
}

void FContextAwareTweeningModel::BlendValues(float InNormalizedValue)
{
	AccessCurrentModel([InNormalizedValue](FTweenModel& Model)
	{
		Model.BlendValues(InNormalizedValue);
	});
}

template <typename TCallback> requires std::is_invocable_v<TCallback, TweeningUtilsEditor::FTweenModel&>
void FContextAwareTweeningModel::AccessCurrentModel(TCallback&& InCallback)
{
	if (SelectionBasedModel.HasAnythingToBlend())
	{
		InCallback(SelectionBasedModel);
	}
	else if (NoKeySelectionModel)
	{
		InCallback(*NoKeySelectionModel.Get());
	}
}
}