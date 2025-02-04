// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CycleFunctionController.h"
#include "Templates/SharedPointerFwd.h"
#include "TweenMouseSlidingController.h"
#include "TweenToolbarController.h"

class FUICommandList;

namespace UE::TweeningUtilsEditor
{
class FFunctionBasedTweenModel;
class ITweenFunctionContainer;

/** Holds functionality that may be reused across modules to add tweening widgets to a toolbar. */
struct TWEENINGUTILSEDITOR_API FTweenControllers
{
	/** Manages the toolbar widget */
	FTweenToolbarController ToolbarController;

	/** Cycles functions (Shift + U). */
	FCycleFunctionController CycleFunctionController;

	/** Allows indirect movement of the slider by using u + Move Mouse */
	FTweenMouseSlidingController MouseSlidingController;
	
	explicit FTweenControllers(
		const TSharedRef<FFunctionBasedTweenModel>& InTweenModel,
		const TSharedRef<FUICommandList>& InCommandList,
		const TSharedRef<ITweenFunctionContainer>& InTweenFunctions
		);
};
}

