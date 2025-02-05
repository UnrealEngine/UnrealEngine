// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BuiltInTweenFunction.h"
#include "Containers/Array.h"
#include "ITweenFunctionContainer.h"
#include "KeyBlendingAbstraction.h"
#include "Templates/SharedPointer.h"

namespace UE::TweeningUtilsEditor
{
/** Contains all the functions from this module, i.e. those specified by EBlendFunction.  */
class TWEENINGUTILSEDITOR_API FBuiltInTweenFunctionContainer : public ITweenFunctionContainer
{
public:

	FBuiltInTweenFunctionContainer();

	/** @return Gets the type of blend function the tween function corresponds to, or unset if you pass in a function not owned by this container. */
	TOptional<EBlendFunction> GetBlendFunctionType(const ITweenFunction& InFunctionToFind) const;

	/** @return The blend function identified by the enum. */
	const ITweenFunction* GetBlendFunction(EBlendFunction InBlendFunction) const;

	//~ Begin ITweenFunctionContainer Interface
	virtual void ForEachFunction(const TFunctionRef<void(const ITweenFunction&)> InConsumer) const override;
	virtual const ITweenFunction* GetFunction(int32 InIndex) const override;
	virtual int32 NumFunctions() const override { return Functions.Num(); }
	virtual TSharedPtr<FUICommandInfo> GetCommandForFunction(const ITweenFunction& InFunction) const override;
	virtual const FSlateBrush* GetIconForFunction(const ITweenFunction& InFunction) const override;
	virtual FLinearColor GetColorForFunction(const ITweenFunction& InFunction) const override;
	virtual FText GetLabelForFunction(const ITweenFunction& InFunction) const override;
	virtual FText GetToolTipForFunction(const ITweenFunction& InFunction) const override;
	virtual FString GetFunctionIdentifier(const ITweenFunction& InFunction) const override;
	//~ Begin ITweenFunctionContainer Interface

private:

	using FTweenArray = TArray<FBuiltInTweenFunction, TInlineAllocator<static_cast<int32>(EBlendFunction::Num)>>;

	/** The built-in functions. */
	const FTweenArray Functions;
};
}
