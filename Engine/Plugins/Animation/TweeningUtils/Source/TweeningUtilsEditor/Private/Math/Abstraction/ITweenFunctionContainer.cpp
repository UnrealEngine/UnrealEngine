// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/Abstraction/ITweenFunctionContainer.h"

#include "Math/Abstraction/ITweenFunction.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/SharedPointer.h"

namespace UE::TweeningUtilsEditor
{
int32 ITweenFunctionContainer::IndexOf(const ITweenFunction& InFunction) const
{
	for (int32 Index = 0; Index < NumFunctions(); ++Index)
	{
		if (GetFunction(Index) == &InFunction)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

const ITweenFunction* ITweenFunctionContainer::FindFunctionByIdentifier(const FString& InIdentifier) const
{
	for (int32 Index = 0; Index < NumFunctions(); ++Index)
	{
		const ITweenFunction* Function = GetFunction(Index);
		if (Function && GetFunctionIdentifier(*Function) == InIdentifier)
		{
			return Function;
		}
	}
	return nullptr;
}
}
