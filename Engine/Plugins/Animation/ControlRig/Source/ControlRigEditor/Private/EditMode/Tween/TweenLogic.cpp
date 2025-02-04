// Copyright Epic Games, Inc. All Rights Reserved.

#include "TweenLogic.h"

#include "ControlRigTweenModel.h"
#include "EditMode/ControlRigEditMode.h"
#include "Framework/Commands/UICommandList.h"
#include "Math/Abstraction/BuiltInTweenFunctionContainer.h"
#include "Misc/SequencerUtils.h"
#include "Templates/SharedPointer.h"
#include "Widgets/MVC/Models/EditorTweenModel.h"

namespace UE::ControlRigEditor
{
namespace TweenLogicDetail
{
static TSharedRef<FControlRigTweenModel> MakeTweenModel(
	TAttribute<TWeakPtr<ISequencer>> InSequencerAttr, const TSharedRef<FControlRigEditMode>& InOwningEditMode,
	const TweeningUtilsEditor::ITweenFunctionContainer& InFunctions
	)
{
	using FModel = TweeningUtilsEditor::TEditorTweenModel<FControlRigTweenModel>;
	TAttribute<TWeakPtr<FCurveEditor>> CurveEditorAttr = TAttribute<TWeakPtr<FCurveEditor>>::CreateLambda([SequencerAttr = InSequencerAttr]
	{
		const TSharedPtr<ISequencer> SequencerPin = SequencerAttr.Get().Pin();
		return GetCurveEditorFromSequencer(SequencerPin);
	});
	// TODO UE-240484: Read preferred function from config
	return MakeShared<FModel>(
		MoveTemp(CurveEditorAttr),	// TTangentFlatteningTweenProxy arg
		MoveTemp(InSequencerAttr), InOwningEditMode, InFunctions.GetFunction(0).ToSharedRef()
		);
}
}
	
FTweenLogic::FTweenLogic(TAttribute<TWeakPtr<ISequencer>> InSequencerAttr, const TSharedRef<FControlRigEditMode>& InOwningEditMode)
	: CommandList(InOwningEditMode->GetCommandBindings().ToSharedRef())
	, TweenFunctions(MakeShared<TweeningUtilsEditor::FBuiltInTweenFunctionContainer>())
	, TweenModel(TweenLogicDetail::MakeTweenModel(MoveTemp(InSequencerAttr), InOwningEditMode, *TweenFunctions)) 
	, Controllers(TweenModel, InOwningEditMode->GetCommandBindings().ToSharedRef(), TweenFunctions)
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
