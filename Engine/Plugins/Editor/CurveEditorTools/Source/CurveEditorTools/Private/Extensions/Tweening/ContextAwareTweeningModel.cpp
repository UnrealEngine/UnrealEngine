// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContextAwareTweeningModel.h"

#include "KeyInsertingTweenModel.h"

namespace UE::CurveEditorTools
{
FContextAwareTweeningModel::FContextAwareTweeningModel(
	TWeakPtr<FCurveEditor> InWeakCurveEditor,
	const TSharedRef<TweeningUtilsEditor::ITweenFunction>& InTweenFunction
	)
	: FFunctionBasedTweenModel(InTweenFunction)
	, CurveEditor(InWeakCurveEditor)
	, SelectionBasedModel(InWeakCurveEditor, InTweenFunction)
	, NoKeySelectionModel(MakeShared<FKeyInsertingTweenModel>(InWeakCurveEditor, InTweenFunction))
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

void FContextAwareTweeningModel::SetTweenFunction(const TSharedRef<TweeningUtilsEditor::ITweenFunction>& InTweenFunction)
{
	Super::SetTweenFunction(InTweenFunction);
	SelectionBasedModel.SetTweenFunction(InTweenFunction);
	if (NoKeySelectionModel)
	{
		NoKeySelectionModel->SetTweenFunction(InTweenFunction);
	}
}

void FContextAwareTweeningModel::StartBlendOperation()
{
	AccessCurrentModel([this](FFunctionBasedTweenModel& Model)
	{
		Model.StartBlendOperation();
	});
}

void FContextAwareTweeningModel::StopBlendOperation()
{
	AccessCurrentModel([](FFunctionBasedTweenModel& Model)
	{
		Model.StopBlendOperation();
	});
}

void FContextAwareTweeningModel::BlendValues(float InNormalizedValue)
{
	AccessCurrentModel([InNormalizedValue](FFunctionBasedTweenModel& Model)
	{
		Model.BlendValues(InNormalizedValue);
	});
}

template <typename TCallback> requires std::is_invocable_v<TCallback, TweeningUtilsEditor::FFunctionBasedTweenModel&>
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
