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
	GetOrCreateToolbarController(InCommandList);
}

TSharedPtr<FExtender> FTweenEditorExtension::MakeToolbarExtender(const TSharedRef<FUICommandList>& InCommandList)
{
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();
	
	Extender->AddToolBarExtension("Tangents", EExtensionHook::After, InCommandList, FToolBarExtensionDelegate::CreateLambda(
		[this, WeakCommandList = InCommandList.ToWeakPtr()](FToolBarBuilder& ToolbarBuilder)
		{
			const TSharedPtr<FUICommandList> CommandListPin = WeakCommandList.Pin();
			if (ensure(CommandListPin) && GetOrCreateToolbarController(CommandListPin.ToSharedRef()))
			{
				ToolbarBuilder.BeginSection("Tween");
				ToolbarController->AddToToolbar(ToolbarBuilder);
				ToolbarBuilder.EndSection();
			}
		}));
	
	return Extender;
}

TSharedPtr<TweeningUtilsEditor::FTweenToolbarController> FTweenEditorExtension::GetOrCreateToolbarController(TSharedRef<FUICommandList> InCommandList)
{
	if (ToolbarController)
	{
		return ToolbarController;
	}

	if (const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin(); ensure(CurveEditorPin))
	{
		using namespace TweeningUtilsEditor;
		
		const TSharedRef<TTransactionalTweenModelProxy<FCurveTweenModel>> TweenModel = MakeShared<TTransactionalTweenModelProxy<FCurveTweenModel>>(
			WeakCurveEditor,
			BlendFunctionContainer->GetFunction(0).ToSharedRef()
			);
		ToolbarController = MakeShared<FTweenToolbarController>(TweenModel, InCommandList, BlendFunctionContainer);
	}
	
	return ToolbarController;
}
}
