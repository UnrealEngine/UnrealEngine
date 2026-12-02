// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "EngineShowFlags.h"
#include "HAL/IConsoleManager.h"

#include "TestHarness.h"

static void SetShowFlagConsoleVariable(const TCHAR* Name, int32 Value)
{
	IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(*FString::Printf(TEXT("ShowFlag.%s"), Name));
	REQUIRE(ConsoleVariable != nullptr);
	ConsoleVariable->Set(Value);
}

TEST_CASE("RenderScene::EngineShowFlags::ApplyForcedFlags", "[RenderScene][Smoke]")
{
	// A host that boots Engine has registered them already
	if (!IConsoleManager::Get().FindConsoleVariable(TEXT("ShowFlag.Bloom")))
	{
		FEngineShowFlags::RegisterForceFlagConsoleVariables();
	}

	static TCustomShowFlag<> CustomFlag(TEXT("EngineShowFlagsTestsCustom"), true /*DefaultEnabled*/);

	SECTION("ShowFlag cvars force engine flags off and on")
	{
		SetShowFlagConsoleVariable(TEXT("Bloom"), 0);
		FEngineShowFlags Forced0(ESFIM_Game);
		Forced0.ApplyForcedFlags();
		CHECK(!Forced0.Bloom);

		SetShowFlagConsoleVariable(TEXT("Bloom"), 1);
		FEngineShowFlags Forced1(ESFIM_All0);
		Forced1.ApplyForcedFlags();
		CHECK(Forced1.Bloom);

		SetShowFlagConsoleVariable(TEXT("Bloom"), 2);
		FEngineShowFlags Unforced(ESFIM_All0);
		Unforced.ApplyForcedFlags();
		CHECK(!Unforced.Bloom);
	}

	SECTION("ShowFlag cvars force custom flags off and on")
	{
		SetShowFlagConsoleVariable(TEXT("EngineShowFlagsTestsCustom"), 0);
		FEngineShowFlags Forced0(ESFIM_Game);
		Forced0.ApplyForcedFlags();
		CHECK(!CustomFlag.IsEnabled(Forced0));

		SetShowFlagConsoleVariable(TEXT("EngineShowFlagsTestsCustom"), 1);
		FEngineShowFlags Forced1(ESFIM_All0);
		Forced1.ApplyForcedFlags();
		CHECK(CustomFlag.IsEnabled(Forced1));

		SetShowFlagConsoleVariable(TEXT("EngineShowFlagsTestsCustom"), 2);
		FEngineShowFlags Unforced(ESFIM_All0);
		Unforced.ApplyForcedFlags();
		CHECK(!CustomFlag.IsEnabled(Unforced));
	}

	SECTION("Forcing keeps the custom flag storage intact")
	{
		// Enough custom flags for a heap allocation of 256 to 383 bits, a capacity that ORing in the inline capacity of 128 would change
		for (int32 Index = 0; Index < 250; ++Index)
		{
			FEngineShowFlags::RegisterCustomShowFlag(*FString::Printf(TEXT("EngineShowFlagsTestsMany%d"), Index), true /*DefaultEnabled*/, SFG_Custom, FText());
		}

		FEngineShowFlags Flags(ESFIM_Game);
		REQUIRE((Flags.CustomShowFlags.Max() & 128) == 0);

		uint8 Before[sizeof(Flags.CustomShowFlags)];
		FMemory::Memcpy(Before, &Flags.CustomShowFlags, sizeof(Before));
		Flags.ApplyForcedFlags();
		CHECK(FMemory::Memcmp(Before, &Flags.CustomShowFlags, sizeof(Before)) == 0);
	}

	SECTION("IsForceFlagSet reads the cvar of a custom flag")
	{
		const uint32 Index = (uint32)FEngineShowFlags::FindIndexByName(TEXT("EngineShowFlagsTestsCustom"));

		// IsForceFlagSet returns true when the flag is not forced
		SetShowFlagConsoleVariable(TEXT("EngineShowFlagsTestsCustom"), 0);
		CHECK(!FEngineShowFlags::IsForceFlagSet(Index));

		SetShowFlagConsoleVariable(TEXT("EngineShowFlagsTestsCustom"), 2);
		CHECK(FEngineShowFlags::IsForceFlagSet(Index));
	}
}

#endif // WITH_LOW_LEVEL_TESTS
