// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS 

#include "Misc/Char.h"
#include <locale.h>
#include <ctype.h>
#include <wctype.h>
#include "Tests/TestHarnessAdapter.h"
#if WITH_LOW_LEVEL_TESTS
#include "TestCommon/Expectations.h"
#endif

namespace crt
{
	int tolower(ANSICHAR c) { return ::tolower(c); }
	int toupper(ANSICHAR c) { return ::toupper(c); }

	int tolower(WIDECHAR c) { return ::towlower(c); }
	int toupper(WIDECHAR c) { return ::towupper(c); }
}

template<typename CharType>
void RunCharTests(uint32 MaxChar)
{
	for (uint32 I = 0; I < MaxChar; ++I)
	{
		// TChar only case-converts ASCII. The CRT is only a valid reference below 128: musl-based CRTs and 
		// C.UTF-8 map all of Unicode even in the "C" locale, which the C standard permits.
		const CharType C = (CharType)I;
		const bool bIsASCII = C < 128;
		CHECK_EQUALS(TEXT("TChar::ToLower()"), TChar<CharType>::ToLower(C), (bIsASCII ? crt::tolower(C) : C));
		CHECK_EQUALS(TEXT("TChar::ToUpper()"), TChar<CharType>::ToUpper(C), (bIsASCII ? crt::toupper(C) : C));
	}
}

TEST_CASE_NAMED(TCharTest, "System::Core::Misc::Char", "[ApplicationContextMask][SmokeFilter]")
{
	const char* CurrentLocale = setlocale(LC_CTYPE, nullptr);
	if (CurrentLocale == nullptr)
	{
		FAIL_CHECK(FString::Printf(TEXT("Locale is null but should be \"C\". Did something call setlocale()?")));
	}
	else if (strcmp("C", CurrentLocale) && strcmp("C.UTF-8", CurrentLocale))
	{
		FAIL_CHECK(FString::Printf(TEXT("Locale is \"%s\" but should be \"C\" or \"C.UTF-8\". Did something call setlocale()?"), ANSI_TO_TCHAR(CurrentLocale)));
	}
	else
	{
		RunCharTests<ANSICHAR>(128);
		RunCharTests<WIDECHAR>(65536);
	}

}

#endif //WITH_TESTS