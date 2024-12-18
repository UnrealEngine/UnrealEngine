// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

class FUICommandInfo;
class FUICommandList;

namespace UE::TweeningUtilsEditor
{
class FFunctionBasedTweenModel;
class FTweenModel;
class ITweenFunctionContainer;

/** Cycles through functions on a tween model. */
class TWEENINGUTILSEDITOR_API FCycleFunctionController : public FNoncopyable
{
public:
	
	/**
	 * @param InTweenModel The model on which the functions will be changed.
	 * @param InTweenFunctions Determines the functions through which you can cycle
	 * @param InCommandList The command list to add / remove the command to / from.
	 * @param InCycleCommand The command that cycles the function
	 */
	explicit FCycleFunctionController(
		const TSharedRef<FFunctionBasedTweenModel>& InTweenModel,
		const TSharedRef<ITweenFunctionContainer>& InTweenFunctions,
		const TSharedRef<FUICommandList>& InCommandList,
		TSharedPtr<FUICommandInfo> InCycleCommand
		);
	/** Version that defauls the cycle command to FTweenUtilsCommands::ChangeAnimSliderTool. */
	explicit FCycleFunctionController(
		const TSharedRef<FFunctionBasedTweenModel>& InTweenModel,
		const TSharedRef<ITweenFunctionContainer>& InTweenFunctions,
		const TSharedRef<FUICommandList>& InCommandList
		); 
	virtual ~FCycleFunctionController();
	
private:
	
	/** The model whose function is updated. */
	const TSharedRef<FFunctionBasedTweenModel> TweenModel;
	/** Holds the functions that can be cycled through. */
	const TSharedRef<ITweenFunctionContainer> TweenFunctions;
	
	/** Used to bind and unbind the CycleCommand command. */
	const TSharedRef<FUICommandList> CommandList;
	/** Invokes CycleToNextFunction. */
	const TSharedPtr<FUICommandInfo> CycleCommand;
	
	/** Sets the next tween function. */
	void CycleToNextFunction();
};
}
