// Copyright Epic Games, Inc. All Rights Reserved.

#include "TweenLogic.h"

#include "ControlRigTweenModel.h"
#include "EditMode/ControlRigEditMode.h"
#include "Framework/Commands/UICommandList.h"
#include "Math/Abstraction/TweenModelArray.h"
#include "Math/Models/EditorTweenModel.h"
#include "Misc/SequencerUtils.h"
#include "Templates/SharedPointer.h"

namespace UE::ControlRigEditor
{
namespace TweenLogicDetail
{
static TUniquePtr<FControlRigTweenModel> MakeTweenModel(
	TAttribute<TWeakPtr<ISequencer>> InSequencerAttr, const TSharedRef<FControlRigEditMode>& InOwningEditMode,
	TweeningUtilsEditor::EBlendFunction BlendFunction
	)
{
	using FModel = TweeningUtilsEditor::TEditorTweenModel<FControlRigTweenModel>;
	TAttribute<TWeakPtr<FCurveEditor>> CurveEditorAttr = TAttribute<TWeakPtr<FCurveEditor>>::CreateLambda([SequencerAttr = InSequencerAttr]
	{
		const TSharedPtr<ISequencer> SequencerPin = SequencerAttr.Get().Pin();
		return GetCurveEditorFromSequencer(SequencerPin);
	});
	
	return MakeUnique<FModel>(
		MoveTemp(CurveEditorAttr),										// TTangentFlatteningTweenProxy arg
		MoveTemp(InSequencerAttr), InOwningEditMode, BlendFunction
		);
}
}
	
FTweenLogic::FTweenLogic(TAttribute<TWeakPtr<ISequencer>> InSequencerAttr, const TSharedRef<FControlRigEditMode>& InOwningEditMode)
	: CommandList(InOwningEditMode->GetCommandBindings().ToSharedRef())
	, TweenModels(MakeShared<TweeningUtilsEditor::FTweenModelArray>(
		[&InSequencerAttr, &InOwningEditMode](TweeningUtilsEditor::EBlendFunction BlendFunction)
		{
			return TweenLogicDetail::MakeTweenModel(InSequencerAttr, InOwningEditMode, BlendFunction);
		}))
	, Controllers(CommandList, TweenModels, TEXT("ControlRigTween"))
{}

TSharedRef<SWidget> FTweenLogic::MakeWidget() const
{
	// Visually move the slider widget when the user uses the U+LMB button command to indirectly move the mouse
	TAttribute<TOptional<float>> OverrideSliderPosition =
		TAttribute<TOptional<float>>::CreateLambda([this]()
		{
			return Controllers.MouseSlidingController.GetCurrentSliderPosition();
		});
	
	FSlimHorizontalToolBarBuilder ToolBarBuilder(CommandList, FMultiBoxCustomization::None);
	ToolBarBuilder.SetStyle(&FAppStyle::Get(), TEXT("ControlRigTweenToolbar"));
	Controllers.ToolbarController.AddToToolbar(ToolBarBuilder, { MoveTemp(OverrideSliderPosition) });
	return ToolBarBuilder.MakeWidget();
}
}
