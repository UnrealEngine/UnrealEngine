// Copyright Epic Games, Inc. All Rights Reserved.

#include "TweenEditorExtension.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "ICurveEditorModule.h"
#include "Math/Abstraction/BuiltInTweenFunctionContainer.h"
#include "Widgets/MVC/Models/CurveTweenModel.h"
#include "Widgets/MVC/Models/TransactionalTweenModelProxy.h"
#include "Widgets/MVC/TweenToolbarController.h"

namespace UE::CurveEditor
{
FTweenEditorExtension::FTweenEditorExtension(TWeakPtr<FCurveEditor> InCurveEditor)
	: WeakCurveEditor(InCurveEditor)
	, BlendFunctionContainer(MakeShared<TweeningUtilsEditor::FBuiltInTweenFunctionContainer>())
{}

void FTweenEditorExtension::BindCommands(TSharedRef<FUICommandList> InCommandList)
{
	InitControllers(InCommandList);
}

TSharedPtr<FExtender> FTweenEditorExtension::MakeToolbarExtender(const TSharedRef<FUICommandList>& InCommandList)
{
	using namespace TweeningUtilsEditor;
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();
	
	Extender->AddToolBarExtension("Tangents", EExtensionHook::After, InCommandList, FToolBarExtensionDelegate::CreateLambda(
		[this, WeakCommandList = InCommandList.ToWeakPtr()](FToolBarBuilder& ToolbarBuilder)
		{
			const TSharedPtr<FUICommandList> CommandListPin = WeakCommandList.Pin();
			if (ensure(CommandListPin) && InitControllers(CommandListPin.ToSharedRef()))
			{
				// Visually move the slider widget when the user uses the U+LMB button command to indirectly move the mouse
				TAttribute<TOptional<float>> OverrideSliderPosition =
					TAttribute<TOptional<float>>::CreateLambda([this]()
					{
						return TweenControllers->MouseSlidingController.GetCurrentSliderPosition();
					});
				
				ToolbarBuilder.BeginStyleOverride(TEXT("CurveEditorTweenToolbar")); // Forces min sizes for combo button
				ToolbarBuilder.BeginSection("Tween");
				TweenControllers->ToolbarController.AddToToolbar(ToolbarBuilder, MoveTemp(OverrideSliderPosition));
				ToolbarBuilder.EndSection();
				ToolbarBuilder.EndStyleOverride();
			}
		}));
	
	return Extender;
}
	
FTweenEditorExtension::FTweenControllers::FTweenControllers(
	const TSharedRef<TweeningUtilsEditor::FFunctionBasedTweenModel>& InTweenModel,
	const TSharedRef<FUICommandList>& InCommandList,
	const TSharedRef<TweeningUtilsEditor::ITweenFunctionContainer>& InTweenFunctions
	)
	: ToolbarController(InTweenModel, InCommandList, InTweenFunctions)
	, CycleFunctionController(InTweenModel, InTweenFunctions, InCommandList)
	, MouseSlidingController(InTweenModel, InCommandList)
{}

bool FTweenEditorExtension::InitControllers(TSharedRef<FUICommandList> InCommandList)
{
	if (TweenControllers)
	{
		return true;
	}

	if (const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin(); ensure(CurveEditorPin))
	{
		using namespace TweeningUtilsEditor;
		const TSharedRef<TTransactionalTweenModelProxy<FCurveTweenModel>> TweenModel = MakeShared<TTransactionalTweenModelProxy<FCurveTweenModel>>(
			WeakCurveEditor,
			BlendFunctionContainer->GetFunction(0).ToSharedRef()
			);
		TweenControllers.Emplace(TweenModel, InCommandList, BlendFunctionContainer);
		return true;
	}
	return false;
}
}
