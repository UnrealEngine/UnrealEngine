// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/Abstraction/BuiltInTweenFunctionContainer.h"

#include "Framework/Commands/UICommandInfo.h"
#include "Math/Abstraction/BuiltInTweenFunction.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

namespace UE::TweeningUtilsEditor
{
static TOptional<EBlendFunction> GetBlendFunctionType(
	const TSharedRef<ITweenFunction>& InFunctionToFind, const TArray<TSharedRef<FBuiltInTweenFunction>>& InFunctions
	)
{
	const int32 Index = InFunctions.IndexOfByPredicate([&InFunctionToFind](const TSharedRef<FBuiltInTweenFunction>& Function)
	{
		return &InFunctionToFind.Get() == &Function.Get();
	});
	// API user can theoretically pass in ANY function so handle that case
	return ensureMsgf(InFunctions.IsValidIndex(Index), TEXT("You passed a function not managed by this container"))
		? InFunctions[Index]->GetBlendFunction()
		: TOptional<EBlendFunction>();
}
	
FBuiltInTweenFunctionContainer::FBuiltInTweenFunctionContainer()
{
	ForEachBlendFunction([this](EBlendFunction BlendFunction){ Functions.Add(MakeShared<FBuiltInTweenFunction>(BlendFunction)); });
}

void FBuiltInTweenFunctionContainer::ForEachFunction(const TFunctionRef<void(const TSharedRef<ITweenFunction>&)> InConsumer) const
{
	for (const TSharedRef<FBuiltInTweenFunction>& Function : Functions)
	{
		InConsumer(Function);
	}
}

TSharedPtr<ITweenFunction> FBuiltInTweenFunctionContainer::GetFunction(int32 InIndex) const
{
	return Functions[InIndex];
}

TSharedPtr<FUICommandInfo> FBuiltInTweenFunctionContainer::GetCommandForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction, Functions);
	return Function ? TweeningUtilsEditor::GetCommandForBlendFunction(*Function) : nullptr;
}

const FSlateBrush* FBuiltInTweenFunctionContainer::GetIconForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction, Functions);
	return Function ? TweeningUtilsEditor::GetUntintedIconForTweenFunction(*Function) : nullptr;
}

FLinearColor FBuiltInTweenFunctionContainer::GetColorForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction, Functions);
	return Function ? TweeningUtilsEditor::GetTintColorForTweenFunction(*Function) : FLinearColor::White;
}

FText FBuiltInTweenFunctionContainer::GetLabelForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction, Functions);
	return Function ? TweeningUtilsEditor::GetLabelForBlendFunction(*Function) : FText::GetEmpty();
}
	
FText FBuiltInTweenFunctionContainer::GetToolTipForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction, Functions);
	return Function ? TweeningUtilsEditor::GetDescriptionForBlendFunction(*Function) : FText::GetEmpty();
}
}
