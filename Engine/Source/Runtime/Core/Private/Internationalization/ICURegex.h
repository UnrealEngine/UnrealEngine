// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "AutoRTFM/Defines.h"
#include "Templates/UniquePtr.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

#if UE_ENABLE_ICU
THIRD_PARTY_INCLUDES_START
	#include <unicode/regex.h>
THIRD_PARTY_INCLUDES_END

/** Where a matcher is, as the calls since its last reset have moved it */
struct FICURegexMatcherPosition
{
	/** The find calls since the last reset. A find that fails makes every later one fail, so MAX_int32 means "until one fails". */
	int32 FindCount = 0;
	/** The region set since the last reset, or INDEX_NONE for the whole input */
	int32 RegionBegin = INDEX_NONE;
	int32 RegionEnd = INDEX_NONE;

	bool operator==(const FICURegexMatcherPosition& Other) const
	{
		return FindCount == Other.FindCount && RegionBegin == Other.RegionBegin && RegionEnd == Other.RegionEnd;
	}
};

/** An ICU matcher, the pattern and converted input that it refers to, and the position that the ICU calls have moved it to */
struct FICURegexMatcherState
{
	TSharedPtr<const icu::RegexPattern> Pattern;
	icu::UnicodeString Input;
	TUniquePtr<icu::RegexMatcher> Matcher;
	FICURegexMatcherPosition Position;
};

/**
 * Manages the lifespan of ICU regex objects.
 * These can be called inside an AutoRTFM transaction. ICU isn't instrumented, so the ICU objects are made and destroyed,
 * and the sets of allocated objects are written, only in the open.
 * An abort frees the owner of an object that closed code created in the transaction without destroying it,
 * so the abort destroys the object.
 * An abort brings back the owner of an object that closed code destroys in the transaction,
 * so that object is destroyed only when the transaction commits.
 */
class FICURegexManager
{
public:
	static void Create();
	static void Destroy();
	static bool IsInitialized();
	static FICURegexManager& Get();

	TWeakPtr<const icu::RegexPattern> CreateRegexPattern(const FString& InSourceString, uint32_t InICURegexFlags);
	void DestroyRegexPattern(TWeakPtr<const icu::RegexPattern>& InICURegexPattern);

	TWeakPtr<FICURegexMatcherState> CreateRegexMatcher(const TWeakPtr<const icu::RegexPattern>& InPattern, const FString& InInputString);
	void DestroyRegexMatcher(TWeakPtr<FICURegexMatcherState>& InICURegexMatcher);

private:
	AUTORTFM_OPEN TWeakPtr<const icu::RegexPattern> CreateRegexPatternInTheOpen(const FString& InSourceString, uint32_t InICURegexFlags, const bool bInDestroyOnAbort);
	AUTORTFM_OPEN void DestroyRegexPatternInTheOpen(const TWeakPtr<const icu::RegexPattern>& InICURegexPattern);

	AUTORTFM_OPEN TWeakPtr<FICURegexMatcherState> CreateRegexMatcherInTheOpen(const TWeakPtr<const icu::RegexPattern>& InPattern, const FString& InInputString, const bool bInDestroyOnAbort);
	AUTORTFM_OPEN void DestroyRegexMatcherInTheOpen(const TWeakPtr<FICURegexMatcherState>& InICURegexMatcher);

	static FICURegexManager* Singleton;

	FCriticalSection AllocatedRegexPatternsCS;
	TSet<TSharedPtr<const icu::RegexPattern>> AllocatedRegexPatterns;

	FCriticalSection AllocatedRegexMatchersCS;
	TSet<TSharedPtr<FICURegexMatcherState>> AllocatedRegexMatchers;
};

#endif
