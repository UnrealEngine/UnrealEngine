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
	: Functions([]()
	{
		FTweenArray Array;
		ForEachBlendFunction([&Array](EBlendFunction BlendFunction){ Array.Emplace(BlendFunction); });
		return Array;
	}())
{}

TOptional<EBlendFunction> FBuiltInTweenFunctionContainer::GetBlendFunctionType(const ITweenFunction& InFunctionToFind) const
{
	const int32 Index = Functions.IndexOfByPredicate([&InFunctionToFind](const FBuiltInTweenFunction& Function)
	{
		return &InFunctionToFind == &Function;
	});
	// API user can theoretically pass in ANY function so handle that case
	return ensureMsgf(Functions.IsValidIndex(Index), TEXT("You passed a function not managed by this container"))
		? Functions[Index].GetBlendFunction()
		: TOptional<EBlendFunction>();
}

const ITweenFunction* FBuiltInTweenFunctionContainer::GetBlendFunction(EBlendFunction InBlendFunction) const
{
	for (const FBuiltInTweenFunction& Function : Functions)
	{
		if (Function.GetBlendFunction() == InBlendFunction)
		{
			return &Function;
		}
	}
	return nullptr;
}

void FBuiltInTweenFunctionContainer::ForEachFunction(const TFunctionRef<void(const ITweenFunction&)> InConsumer) const
{
	for (const FBuiltInTweenFunction& Function : Functions)
	{
		InConsumer(Function);
	}
}

const ITweenFunction* FBuiltInTweenFunctionContainer::GetFunction(int32 InIndex) const
{
	return &Functions[InIndex];
}

TSharedPtr<FUICommandInfo> FBuiltInTweenFunctionContainer::GetCommandForFunction(const ITweenFunction& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetCommandForBlendFunction(*Function) : nullptr;
}

const FSlateBrush* FBuiltInTweenFunctionContainer::GetIconForFunction(const ITweenFunction& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetUntintedIconForTweenFunction(*Function) : nullptr;
}

FLinearColor FBuiltInTweenFunctionContainer::GetColorForFunction(const ITweenFunction& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetTintColorForTweenFunction(*Function) : FLinearColor::White;
}

FText FBuiltInTweenFunctionContainer::GetLabelForFunction(const ITweenFunction& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetLabelForBlendFunction(*Function) : FText::GetEmpty();
}
	
FText FBuiltInTweenFunctionContainer::GetToolTipForFunction(const ITweenFunction& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetDescriptionForBlendFunction(*Function) : FText::GetEmpty();
}

FString FBuiltInTweenFunctionContainer::GetFunctionIdentifier(const ITweenFunction& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? BlendFunctionToString(*Function) : FString();
}
}
