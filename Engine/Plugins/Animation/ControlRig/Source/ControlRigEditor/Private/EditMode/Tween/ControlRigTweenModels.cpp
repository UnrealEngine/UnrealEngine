// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigTweenModels.h"

#include "ControlRigTweenModel.h"
#include "Math/Abstraction/TweenRangeTemplates.h"
#include "Math/Models/CurveTimeOffsetTweenModel.h"
#include "Math/Models/EditorTweenModel.h"
#include "Misc/SequencerUtils.h"

namespace UE::ControlRigEditor
{
namespace TweenDetail
{
static TAttribute<TWeakPtr<FCurveEditor>> MakeCurveEditorAttribute(TAttribute<TWeakPtr<ISequencer>> InSequencerAttr)
{
	return TAttribute<TWeakPtr<FCurveEditor>>::CreateLambda([SequencerAttr = InSequencerAttr]
	{
		const TSharedPtr<ISequencer> SequencerPin = SequencerAttr.Get().Pin();
		return GetCurveEditorFromSequencer(SequencerPin);
	});
}

static TArray<TweeningUtilsEditor::FTweenModelUIEntry> MakeTweenModels(
	const TAttribute<TWeakPtr<ISequencer>>& InSequencerAttr, const TSharedRef<FControlRigEditMode>& InOwningEditMode
	)
{
	using namespace TweeningUtilsEditor;

	const TAttribute<TWeakPtr<FCurveEditor>> CurveEditorAttr = MakeCurveEditorAttribute(InSequencerAttr);
	TArray<FTweenModelUIEntry> Result;
	ForEachCurveTweenable([&InSequencerAttr, &InOwningEditMode, &CurveEditorAttr, &Result]<EBlendFunction BlendFunction>
	{
		using FModel = TEditorTweenModel<TControlRigTweenModel<BlendFunction>>;
		TUniquePtr<FModel> TweenModel = MakeUnique<FModel>(
			CurveEditorAttr,										// TTangentFlatteningTweenProxy arg
			InSequencerAttr, InOwningEditMode						// FControlRigTweenModel args
			);
		Result.Emplace(MoveTemp(TweenModel), FTweenModelDisplayInfo(BlendFunction));
	});

	Result.Emplace(
		MakeUnique<TEditorTweenModel<FCurveTimeOffsetTweenModel>>(
			CurveEditorAttr,		// TTangentFlatteningTweenProxy arg
			CurveEditorAttr			// FCurveTimeOffsetTweenModel args
			),
		FTweenModelDisplayInfo(EBlendFunction::TimeOffset)
	);

	return Result;
}
}

FControlRigTweenModels::FControlRigTweenModels(
	const TAttribute<TWeakPtr<ISequencer>>& InSequencerAttr, const TSharedRef<FControlRigEditMode>& InOwningEditMode
	)
	: FTweenModelArray(TweenDetail::MakeTweenModels(InSequencerAttr, InOwningEditMode))
{}
}
