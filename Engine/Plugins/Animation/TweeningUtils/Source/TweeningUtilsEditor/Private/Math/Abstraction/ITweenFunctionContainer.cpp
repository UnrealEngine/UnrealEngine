// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/Abstraction/ITweenFunctionContainer.h"

#include "Math/Abstraction/ITweenFunction.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/SharedPointer.h"

namespace UE::TweeningUtilsEditor
{
int32 ITweenFunctionContainer::IndexOf(const TSharedRef<ITweenFunction>& InFunction) const
{
	for (int32 Index = 0; Index < NumFunctions(); ++Index)
	{
		if (GetFunction(Index) == InFunction)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

TSharedPtr<ITweenFunction> ITweenFunctionContainer::FindFunctionByIdentifier(const FString& InIdentifier) const
{
	for (int32 Index = 0; Index < NumFunctions(); ++Index)
	{
		const TSharedPtr<ITweenFunction> Function = GetFunction(Index);
		if (GetFunctionIdentifier(Function.ToSharedRef()) == InIdentifier)
		{
			return Function;
		}
	}
	return nullptr;
}
}
