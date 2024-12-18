// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/MVC/CycleFunctionController.h"

#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "Math/Abstraction/ITweenFunctionContainer.h"
#include "TweeningUtilsCommands.h"
#include "Widgets/MVC/Models/FunctionBasedTweenModel.h"

namespace UE::TweeningUtilsEditor
{
FCycleFunctionController::FCycleFunctionController(
	const TSharedRef<FFunctionBasedTweenModel>& InTweenModel,
	const TSharedRef<ITweenFunctionContainer>& InTweenFunctions,
	const TSharedRef<FUICommandList>& InCommandList,
	TSharedPtr<FUICommandInfo> InCycleCommand
	)
	: TweenModel(InTweenModel)
	, TweenFunctions(InTweenFunctions)
	, CommandList(InCommandList)
	, CycleCommand(MoveTemp(InCycleCommand))
{
	check(CycleCommand);
	CommandList->MapAction(CycleCommand, FExecuteAction::CreateRaw(this, &FCycleFunctionController::CycleToNextFunction));
}

FCycleFunctionController::FCycleFunctionController(
	const TSharedRef<FFunctionBasedTweenModel>& InTweenModel,
	const TSharedRef<ITweenFunctionContainer>& InTweenFunctions,
	const TSharedRef<FUICommandList>& InCommandList
	)
	: FCycleFunctionController(InTweenModel, InTweenFunctions, InCommandList, FTweeningUtilsCommands::Get().ChangeAnimSliderTool)
{}

FCycleFunctionController::~FCycleFunctionController()
{
	CommandList->UnmapAction(CycleCommand);
}

void FCycleFunctionController::CycleToNextFunction()
{
	const int32 Index = TweenFunctions->IndexOf(TweenModel->GetTweenFunction());
	if (ensure(TweenFunctions->IsValidIndex(Index)))
	{
		const int32 NextIndex = TweenFunctions->IsValidIndex(Index + 1) ? Index + 1 : 0;
		TweenModel->SetTweenFunction(TweenFunctions->GetFunction(NextIndex).ToSharedRef());
	}
}
}
