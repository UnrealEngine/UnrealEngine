// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/OsReleaseParser.h"

namespace UE::Core::Private
{

TMap<FString, FString> ParseOsReleaseLines(TConstArrayView<FString> Lines)
{
	TMap<FString, FString> Contents;
	for (const FString& Line : Lines)
	{
		FString CleanLine = Line.TrimStartAndEnd();
		FString KeyString;
		FString ValueString;
		// Skip Comments
		if (!CleanLine.StartsWith("#"))
		{
			if (CleanLine.Split(TEXT("="), &KeyString, &ValueString, ESearchCase::CaseSensitive))
			{
				KeyString.TrimStartAndEndInline();
				ValueString.TrimStartAndEndInline();
				if (ValueString.Left(1) == TEXT("\""))
				{
					ValueString.RightChopInline(1, EAllowShrinking::No);
				}
				if (ValueString.Right(1) == TEXT("\""))
				{
					ValueString.LeftChopInline(1, EAllowShrinking::No);
				}
				Contents.Add(MoveTemp(KeyString), MoveTemp(ValueString));
			}
		}
	}
	return Contents;
}

} // namespace UE::Core::Private
