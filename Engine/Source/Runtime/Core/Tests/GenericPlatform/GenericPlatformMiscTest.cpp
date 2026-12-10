// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS 

#include "GenericPlatform/GenericPlatformMisc.h"

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"
#include "Tests/TestHarnessAdapter.h"

TEST_CASE_NAMED(FGenericPlatformMiscTest, "System::Core::GenericPlatform::Misc", "[Core][GenericPlatform][SmokeFilter]")
{
	const FString Prefix(FGenericPlatformMisc::GetPakFilenamePrefix());

	SECTION("Parse pakchunk index")
	{
		CHECK(1 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("1-Windows")));
		CHECK(12 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(TEXT("../../../Content/Paks/") + Prefix + TEXT("12-Windows")));
		CHECK(42 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("42")));
		CHECK(INDEX_NONE == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix));
	}

	SECTION("Parse named pakchunk index")
	{
		// Preserve any binding the running process already installed (e.g. the asset
		// manager binds this in game/editor contexts) and restore it on section exit.
		TDelegate<int32(const FString&)> PreviousDelegate;
		Swap(PreviousDelegate, FCoreDelegates::PakChunkIdOverrideDelegate);
		ON_SCOPE_EXIT
		{
			Swap(FCoreDelegates::PakChunkIdOverrideDelegate, PreviousDelegate);
		};

		FCoreDelegates::PakChunkIdOverrideDelegate.BindLambda([](const FString& InPakchunkName)
		{
			return InPakchunkName == TEXT("Test") ? 13 : INDEX_NONE;
		});

		// Undelimited named chunk.
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Test-Windows")));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Test")));
		// Legacy delimiter-wrapped named chunk is still accepted.
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("-Test-Windows")));
		// optional/ondemand markers are stripped before the name is resolved, in any stacked order.
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testoptional-Windows")));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testondemand-Windows")));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testondemandoptional-Windows")));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("-Test-optional-Windows")));
		// iad/fatiad containers resolve to the chunk they were pulled out of.
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testiad-Windows")));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testfatiad-Windows")));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testiadondemand-Windows")));
		// Unknown name has no mapping.
		CHECK(INDEX_NONE == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("BattleRoyale-Windows")));
		// Numeric identifiers never consult the lookup, including with markers.
		CHECK(7 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("7-Windows")));
		CHECK(7 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("7optional-Windows")));
		CHECK(7 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("7iad-Windows")));
	}

	SECTION("Parse named pakchunk index with an explicit resolver")
	{
		TDelegate<int32(const FString&)> PreviousDelegate;
		Swap(PreviousDelegate, FCoreDelegates::PakChunkIdOverrideDelegate);
		ON_SCOPE_EXIT
		{
			Swap(FCoreDelegates::PakChunkIdOverrideDelegate, PreviousDelegate);
		};

		// The explicit resolver must be used instead of the process-wide delegate.
		FCoreDelegates::PakChunkIdOverrideDelegate.BindLambda([](const FString& InPakchunkName)
		{
			return 99;
		});

		auto Resolver = [](FStringView InPakchunkName)
		{
			return InPakchunkName == TEXTVIEW("Test") ? 13 : INDEX_NONE;
		};

		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Test"), Resolver));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testondemand"), Resolver));
		// A postfix after the first delimiter is dropped before the name is resolved.
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testondemand-epic"), Resolver));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testondemand-high-Windows"), Resolver));
		CHECK(INDEX_NONE == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("BattleRoyale"), Resolver));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testiad-Windows"), Resolver));
		CHECK(13 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("Testfatiad-Windows"), Resolver));
		CHECK(100 == FGenericPlatformMisc::GetPakchunkIndexFromPakFile(Prefix + TEXT("100fatiad-Windows"), Resolver));
	}
}

#endif // WITH_TESTS
