// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/ExpectedMessage.h"

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Regex.h"

namespace UE::Testing::Private
{

FRegexPattern MakeExpectedMessageRegex(FStringView Pattern, EAutomationExpectedMessageFlags::MatchType CompareType)
{
	return FRegexPattern(CompareType == EAutomationExpectedMessageFlags::Exact ? FString::Printf(TEXT("^%s$"), *FString(Pattern)) : FString(Pattern), ERegexPatternFlags::CaseInsensitive);
}

bool MatchesExpectedMessage(FStringView Message, FStringView Pattern, const FRegexPattern* Regex, EAutomationExpectedMessageFlags::MatchType CompareType)
{
	if (Regex)
	{
		FRegexMatcher MessageMatcher(*Regex, FString(Message));
		return MessageMatcher.FindNext();
	}

	if (CompareType == EAutomationExpectedMessageFlags::Exact)
	{
		return Message.Equals(Pattern, ESearchCase::IgnoreCase);
	}
	return Message.Contains(Pattern, ESearchCase::IgnoreCase);
}

} // namespace UE::Testing::Private
