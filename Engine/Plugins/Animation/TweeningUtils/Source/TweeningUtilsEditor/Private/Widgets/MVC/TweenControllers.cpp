// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/MVC/TweenControllers.h"

#include "Widgets/MVC/Models/FunctionBasedTweenModel.h"

namespace UE::TweeningUtilsEditor
{
FTweenControllers::FTweenControllers(
	const TSharedRef<FFunctionBasedTweenModel>& InTweenModel,
	const TSharedRef<FUICommandList>& InCommandList,
	const TSharedRef<ITweenFunctionContainer>& InTweenFunctions
	)
	: ToolbarController(InTweenModel, InCommandList, InTweenFunctions)
	, CycleFunctionController(InTweenModel, InTweenFunctions, InCommandList)
	, MouseSlidingController(InTweenModel, InCommandList)
	{}
}
