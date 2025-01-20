// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/FunctionFwd.h"
#include "Templates/SharedPointerFwd.h"

class FString;
class FText;
class FUICommandInfo;
struct FLinearColor;
struct FSlateBrush;

namespace UE::TweeningUtilsEditor
{
class ITweenFunction;

/** This acts as the source of functions displayed in UI, e.g. by FTweenToolbarController. */
class ITweenFunctionContainer
{
public:

	/** Iterates through all the functions */
	virtual void ForEachFunction(const TFunctionRef<void(const TSharedRef<ITweenFunction>&)> InConsumer) const = 0;

	/** @return The function at InIndex. */
	virtual TSharedPtr<ITweenFunction> GetFunction(int32 InIndex) const = 0;
	/** @return The number of functions contained. */
	virtual int32 NumFunctions() const = 0;
	/** @return The index of InFunction if found and INDEX_NONE if not. */
	TWEENINGUTILSEDITOR_API int32 IndexOf(const TSharedRef<ITweenFunction>& InFunction) const;
	/** @return Whether InIndex is a valid argument for GetFunction. */
	bool IsValidIndex(int32 InIndex) const { return InIndex >= 0 && InIndex < NumFunctions(); }

	/** @return The command that is used to select the function */
	virtual TSharedPtr<FUICommandInfo> GetCommandForFunction(const TSharedRef<ITweenFunction>& InFunction) const = 0;

	/** @return The un-tinted icon to display the function in the UI with */
	virtual const FSlateBrush* GetIconForFunction(const TSharedRef<ITweenFunction>& InFunction) const = 0;
	/** @return The color that represents the function in the UI */
	virtual FLinearColor GetColorForFunction(const TSharedRef<ITweenFunction>& InFunction) const = 0;

	/** @return The label to display in the combo button */
	virtual FText GetLabelForFunction(const TSharedRef<ITweenFunction>& InFunction) const = 0;
	/** @return The description to displayed, e.g. in tool tips. */
	virtual FText GetToolTipForFunction(const TSharedRef<ITweenFunction>& InFunction) const = 0;

	/** @return Identifier that uniquely identifies this function. Used e.g. to encode the function type in a config file. */
	virtual FString GetFunctionIdentifier(const TSharedRef<ITweenFunction>& InFunction) const = 0;
	/** @return The function identified by the InIdentifier (as returned by a call to GetFunctionIdentifier). */
	TWEENINGUTILSEDITOR_API TSharedPtr<ITweenFunction> FindFunctionByIdentifier(const FString& InIdentifier) const;

	virtual ~ITweenFunctionContainer() = default;
};
}
