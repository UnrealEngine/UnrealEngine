// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/Abstraction/BuiltInTweenFunctionContainer.h"

#include "Containers/UnrealString.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Math/Abstraction/BuiltInTweenFunction.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

namespace UE::TweeningUtilsEditor
{
FBuiltInTweenFunctionContainer::FBuiltInTweenFunctionContainer()
{
	ForEachBlendFunction([this](EBlendFunction BlendFunction){ Functions.Add(MakeShared<FBuiltInTweenFunction>(BlendFunction)); });
}

TOptional<EBlendFunction> FBuiltInTweenFunctionContainer::GetBlendFunctionType(const TSharedRef<ITweenFunction>& InFunctionToFind) const
{
	const int32 Index = Functions.IndexOfByPredicate([&InFunctionToFind](const TSharedRef<FBuiltInTweenFunction>& Function)
	{
		return &InFunctionToFind.Get() == &Function.Get();
	});
	// API user can theoretically pass in ANY function so handle that case
	return ensureMsgf(Functions.IsValidIndex(Index), TEXT("You passed a function not managed by this container"))
		? Functions[Index]->GetBlendFunction()
		: TOptional<EBlendFunction>();
}

TSharedPtr<ITweenFunction> FBuiltInTweenFunctionContainer::GetBlendFunction(EBlendFunction InBlendFunction) const
{
	for (const TSharedRef<FBuiltInTweenFunction>& Function : Functions)
	{
		if (Function->GetBlendFunction() == InBlendFunction)
		{
			return Function;
		}
	}
	return nullptr;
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
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetCommandForBlendFunction(*Function) : nullptr;
}

const FSlateBrush* FBuiltInTweenFunctionContainer::GetIconForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetUntintedIconForTweenFunction(*Function) : nullptr;
}

FLinearColor FBuiltInTweenFunctionContainer::GetColorForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetTintColorForTweenFunction(*Function) : FLinearColor::White;
}

FText FBuiltInTweenFunctionContainer::GetLabelForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetLabelForBlendFunction(*Function) : FText::GetEmpty();
}
	
FText FBuiltInTweenFunctionContainer::GetToolTipForFunction(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetDescriptionForBlendFunction(*Function) : FText::GetEmpty();
}

FString FBuiltInTweenFunctionContainer::GetFunctionIdentifier(const TSharedRef<ITweenFunction>& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? BlendFunctionToString(*Function) : FString();
}
}
