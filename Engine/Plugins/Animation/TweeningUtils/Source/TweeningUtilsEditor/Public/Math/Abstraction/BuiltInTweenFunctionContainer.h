// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "ITweenFunctionContainer.h"
#include "Templates/SharedPointer.h"

namespace UE::TweeningUtilsEditor
{
class FBuiltInTweenFunction;
enum class EBlendFunction : uint8;

/** Contains all the functions from this module, i.e. those specified by EBlendFunction.  */
class TWEENINGUTILSEDITOR_API FBuiltInTweenFunctionContainer : public ITweenFunctionContainer
{
public:

	FBuiltInTweenFunctionContainer();

	/** @return Gets the type of blend function the tween function corresponds to, or unset if you pass in a function not owned by this container. */
	TOptional<EBlendFunction> GetBlendFunctionType(const TSharedRef<ITweenFunction>& InFunctionToFind) const;

	/** @return The blend function identified by the enum. */
	TSharedPtr<ITweenFunction> GetBlendFunction(EBlendFunction InBlendFunction) const;

	//~ Begin ITweenFunctionContainer Interface
	virtual void ForEachFunction(const TFunctionRef<void(const TSharedRef<ITweenFunction>&)> InConsumer) const override;
	virtual TSharedPtr<ITweenFunction> GetFunction(int32 InIndex) const override;
	virtual int32 NumFunctions() const override { return Functions.Num(); }
	virtual TSharedPtr<FUICommandInfo> GetCommandForFunction(const TSharedRef<ITweenFunction>& InFunction) const override;
	virtual const FSlateBrush* GetIconForFunction(const TSharedRef<ITweenFunction>& InFunction) const override;
	virtual FLinearColor GetColorForFunction(const TSharedRef<ITweenFunction>& InFunction) const override;
	virtual FText GetLabelForFunction(const TSharedRef<ITweenFunction>& InFunction) const override;
	virtual FText GetToolTipForFunction(const TSharedRef<ITweenFunction>& InFunction) const override;
	virtual FString GetFunctionIdentifier(const TSharedRef<ITweenFunction>& InFunction) const override;
	//~ Begin ITweenFunctionContainer Interface

private:

	/** The built-in functions. */
	TArray<TSharedRef<FBuiltInTweenFunction>> Functions;
};
}
