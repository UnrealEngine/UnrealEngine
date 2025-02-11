// Copyright Epic Games, Inc. All Rights Reserved.

#include "TweenEditorExtension.h"

#include "ContextAwareTweeningModel.h"
#include "CurveEditor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Math/Abstraction/BuiltInTweenFunctionContainer.h"
#include "Misc/Optional.h"
#include "Widgets/MVC/Models/EditorTweenModel.h"
#include "Widgets/MVC/TweenToolbarController.h"

namespace UE::CurveEditorTools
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
	
	Extender->AddToolBarExtension("Adjustment", EExtensionHook::After, InCommandList, FToolBarExtensionDelegate::CreateLambda(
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
				TweenControllers->ToolbarController.AddToToolbar(ToolbarBuilder, { MoveTemp(OverrideSliderPosition) });
				ToolbarBuilder.EndSection();
				ToolbarBuilder.EndStyleOverride();
			}
		}));
	
	return Extender;
}

bool FTweenEditorExtension::InitControllers(TSharedRef<FUICommandList> InCommandList)
{
	if (TweenControllers)
	{
		return true;
	}

	if (const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin(); ensure(CurveEditorPin))
	{
		using namespace TweeningUtilsEditor;
		
		const FName FeatureName = TEXT("CurveEditorTween"); // The key in UTweeningToolsUserSettings from which to look up the preferred function.
		const ITweenFunction& DefaultFunction = *BlendFunctionContainer->GetFunction(0); // Use 1st function if no preferred function is in config.
		
		using FModel = TEditorTweenModel<FContextAwareTweeningModel>;
		const TSharedRef<FModel> TweenModel = MakeShared<FModel>(
			FeatureName, *BlendFunctionContainer,	// TUserPreferredTweenProxy
			WeakCurveEditor,							// TTangentFlatteningTweenProxy arg
			WeakCurveEditor, DefaultFunction			// FContextAwareTweeningModel args
			);
		TweenControllers.Emplace(TweenModel, InCommandList, BlendFunctionContainer);
		
		return true;
	}
	return false;
}
}
