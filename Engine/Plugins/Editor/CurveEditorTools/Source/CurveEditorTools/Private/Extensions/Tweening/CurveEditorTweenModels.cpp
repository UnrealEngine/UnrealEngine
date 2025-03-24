// Copyright Epic Games, Inc. All Rights Reserved.

#include "CurveEditorTweenModels.h"

#include "ContextAwareTweeningModel.h"
#include "Math/Models/EditorTweenModel.h"

namespace UE::CurveEditorTools
{
namespace TweenDetail
{
static TArray<TweeningUtilsEditor::FTweenModelUIEntry> MakeTweenModels(TWeakPtr<FCurveEditor> InCurveEditor)
{
	using namespace TweeningUtilsEditor;
	
	TArray<FTweenModelUIEntry> Result;
	ForEachCurveTweenable([&InCurveEditor, &Result]<EBlendFunction TBlendFunction>
	{
		using FModel = TEditorTweenModel<TContextAwareTweeningModel<TBlendFunction>>;

		TUniquePtr<FModel> TweenModel = MakeUnique<FModel>(
			InCurveEditor,			// TTangentFlatteningTweenProxy arg
			InCurveEditor			// FContextAwareTweeningModel args
			);
		Result.Emplace(MoveTemp(TweenModel), FTweenModelDisplayInfo(TBlendFunction));
	});

	return Result;
}
}
	
FCurveEditorTweenModels::FCurveEditorTweenModels(TWeakPtr<FCurveEditor> InCurveEditor)
	: FTweenModelArray(TweenDetail::MakeTweenModels(InCurveEditor))
{}
}
