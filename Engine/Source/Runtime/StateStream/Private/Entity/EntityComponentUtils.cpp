// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Entity/EntityComponentUtils.h"

namespace UE::StateStream::Private
{
	FString ExtractTypeName(const char* FunctionSignature)
	{
		const FString Full(FunctionSignature);
		// The short name ends at the last '>' (MSVC: "...GetTypeName<struct UE::A::FName>(void)") or at the closing ']' (GCC
		// and Clang: "...GetTypeName() [with ComponentType = UE::A::FName]"), and starts after the last '::' or space before it
		int32 EndIndex = INDEX_NONE;
		if (Full.EndsWith(TEXT("]")))
		{
			EndIndex = Full.Len() - 1;
		}
		else
		{
			Full.FindLastChar(TEXT('>'), EndIndex);
		}
		if (EndIndex == INDEX_NONE)
		{
			EndIndex = Full.Len();
		}
		int32 StartIndex = EndIndex - 1;
		while (StartIndex > 0)
		{
			if (Full[StartIndex] == TEXT(':') && Full[StartIndex - 1] == TEXT(':'))
			{
				StartIndex++;
				break;
			}
			if (Full[StartIndex] == TEXT(' '))
			{
				StartIndex++;
				break;
			}
			StartIndex--;
		}
		return Full.Mid(StartIndex, EndIndex - StartIndex);
	}
}
