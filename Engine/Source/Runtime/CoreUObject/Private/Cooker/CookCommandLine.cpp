// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/CookCommandLine.h"

#if WITH_EDITOR

#include "Misc/Parse.h"
#include "Misc/StringBuilder.h"

namespace UE::Cook
{

// Only the matching tokens are returned because modifications of unrelated commandline arguments should not cause invalidation of the packages that depend only on their specified subset of arguments
FString GetStrippedCommandLine(const TCHAR* CommandLine, TConstArrayView<FStringView> ArgumentNames)
{
	TStringBuilder<256> Result;
	FString Token;
	const TCHAR* Stream = CommandLine;
	for (;;)
	{
		// FParse::Token returns false for an empty quoted token, so stop on lack of progress instead
		const TCHAR* TokenStart = Stream;
		FParse::Token(Stream, Token, false /* bUseEscape */);
		if (Stream == TokenStart)
		{
			break;
		}

		FStringView Name(Token);
		if (!Name.IsEmpty() && Name[0] == TEXT('-'))
		{
			Name.RightChopInline(1);
		}
		int32 EqualsIndex;
		if (Name.FindChar(TEXT('='), EqualsIndex))
		{
			Name.LeftInline(EqualsIndex);
		}

		for (FStringView ArgumentName : ArgumentNames)
		{
			if (Name.Equals(ArgumentName, ESearchCase::IgnoreCase))
			{
				if (Result.Len() > 0)
				{
					Result << TEXT(' ');
				}
				Result << Token;
				break;
			}
		}
	}
	return FString(Result);
}

} // namespace UE::Cook

#endif // WITH_EDITOR
