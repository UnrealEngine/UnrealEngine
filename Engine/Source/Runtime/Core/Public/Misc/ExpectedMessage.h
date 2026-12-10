// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "CoreTypes.h"

class FRegexPattern;

/** Flags for indicating the matching type to use for an expected message */
namespace EAutomationExpectedMessageFlags
{
	enum MatchType
	{
		// When matching expected messages, do so exactly.
		Exact,
		// When matching expected messages, just see if the message string is contained in the string to be evaluated.
		Contains,
	};

	inline const TCHAR* ToString(EAutomationExpectedMessageFlags::MatchType ThisType)
	{
		switch (ThisType)
		{
		case Contains:
			return TEXT("Contains");
		case Exact:
			return TEXT("Exact");
		}
		return TEXT("Unknown");
	}
}

/** Flags for indicating the matching type to use for an expected error message. Aliased for backwards compatibility. */
namespace EAutomationExpectedErrorFlags = EAutomationExpectedMessageFlags;

/** Matching of the log messages a test expects, shared by the automation tests and the low level tests */
namespace UE::Testing::Private
{
	/** Regular expression a message is matched with, case insensitively. With Exact, it must match the whole message. */
	CORE_API FRegexPattern MakeExpectedMessageRegex(FStringView Pattern, EAutomationExpectedMessageFlags::MatchType CompareType);

	/**
	 * Whether a message matches an expected message. With Regex, the message must match the regular expression made by
	 * MakeExpectedMessageRegex. Otherwise it must contain Pattern, or with Exact be Pattern, ignoring case.
	 */
	CORE_API bool MatchesExpectedMessage(FStringView Message, FStringView Pattern, const FRegexPattern* Regex, EAutomationExpectedMessageFlags::MatchType CompareType);
}
