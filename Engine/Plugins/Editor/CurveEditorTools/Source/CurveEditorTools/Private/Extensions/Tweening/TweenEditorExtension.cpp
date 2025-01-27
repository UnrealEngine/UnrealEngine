// Copyright Epic Games, Inc. All Rights Reserved.

#include "TweenEditorExtension.h"

#include "ContextAwareTweeningModel.h"
#include "CurveEditor.h"
#include "CurveEditorToolsUserSettings.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Math/Abstraction/BuiltInTweenFunctionContainer.h"
#include "Misc/Optional.h"
#include "TangentFlatteningTweenProxy.h"
#include "Widgets/MVC/Models/TransactionalTweenModelProxy.h"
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

		const TSharedPtr<ITweenFunction> PreferredFunction = BlendFunctionContainer->FindFunctionByIdentifier(
			UCurveEditorToolsUserSettings::Get()->GetPreferredTweenFunction()
			);
		const TSharedRef<ITweenFunction> InitialFunction = PreferredFunction
			? PreferredFunction.ToSharedRef() : BlendFunctionContainer->GetFunction(0).ToSharedRef();
		
		using FModel = TTransactionalTweenModelProxy<TTangentFlatteningTweenProxy<FContextAwareTweeningModel>>;
		const TSharedRef<FModel> TweenModel = MakeShared<FModel>(
			WeakCurveEditor,					// TTangentFlatteningTweenProxy arg
			WeakCurveEditor, InitialFunction	// FContextAwareTweeningModel args
			);
		TweenControllers.Emplace(TweenModel, InCommandList, BlendFunctionContainer);
		TweenControllers->ToolbarController.OnTweenFunctionChanged().AddRaw(this, &FTweenEditorExtension::OnTweenFunctionSelected);
		
		return true;
	}
	return false;
}

void FTweenEditorExtension::OnTweenFunctionSelected(const TSharedRef<TweeningUtilsEditor::ITweenFunction>& InFunction) const
{
	const FString& FunctionConfigId = BlendFunctionContainer->GetFunctionIdentifier(InFunction);
	UCurveEditorToolsUserSettings::Get()->SetPreferredTweenFunction(FunctionConfigId);
}
}
