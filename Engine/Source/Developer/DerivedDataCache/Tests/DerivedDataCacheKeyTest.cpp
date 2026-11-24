// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "DerivedDataCacheKey.h"

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DerivedDataCacheInterface.h"
#include "TestHarness.h"

namespace UE::DerivedData
{

TEST_CASE("DerivedData::Cache::Key::BuildLegacyCacheKeyString", "[DerivedData]")
{
	struct FTestCase
	{
		const TCHAR* PluginName;
		const TCHAR* VersionString;
		const TCHAR* Suffix;
		const TCHAR* Expected;
	};

	const FTestCase TestCases[]
	{
		{ TEXT(""),           TEXT(""),       TEXT(""),             TEXT("__") },
		{ TEXT("TEXTURE"),    TEXT("ABC_1"),  TEXT("Suffix$09az"),  TEXT("TEXTURE_ABC_1_Suffix$09az") },
		{ TEXT("TEXTURE"),    TEXT("v1.2"),   TEXT("a b-c"),        TEXT("TEXTURE_v1$2e2_a$20b$2dc") },
		{ TEXT("USDSTREAM_"), TEXT("{G}"),    TEXT("/Root/Prim"),   TEXT("USDSTREAM__$7bG$7d_$2fRoot$2fPrim") },
		{ TEXT("A"),          TEXT("\u00e9"), TEXT("\u20ac\x01"),   TEXT("A_$e9_$20ac$1") },
	};

	for (const FTestCase& TestCase : TestCases)
	{
		const FString String = BuildLegacyCacheKeyString(TestCase.PluginName, TestCase.VersionString, TestCase.Suffix);
		CAPTURE(TestCase.Expected);
		CHECK(String.Equals(TestCase.Expected, ESearchCase::CaseSensitive));
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		CHECK(String.Equals(FDerivedDataCacheInterface::BuildCacheKey(TestCase.PluginName, TestCase.VersionString, TestCase.Suffix), ESearchCase::CaseSensitive));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		CHECK(ConvertLegacyCacheKey(String) == BuildLegacyCacheKey(TestCase.PluginName, TestCase.VersionString, TestCase.Suffix));
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	CHECK(FDerivedDataCacheInterface::SanitizeCacheKey(TEXT("a_b c$")).Equals(TEXT("a_b$20c$"), ESearchCase::CaseSensitive));
	CHECK(FDerivedDataCacheInterface::IsValidCacheChar(TEXT('$')));
	CHECK(FDerivedDataCacheInterface::IsValidCacheChar(TEXT('_')));
	CHECK_FALSE(FDerivedDataCacheInterface::IsValidCacheChar(TEXT('-')));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
