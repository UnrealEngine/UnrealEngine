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

#define ENGINE_SHOW_FLAGS_TEST_MODULAR_FLAGS(Flag, FixedFlag) \
	Flag(First, FText()) \
	Flag(Second, FText()) \
	FixedFlag(1, Fixed, FText()) \
	Flag(EditorOnly, FText(), .DefaultOn = EShowFlagInitModes::Editor | EShowFlagInitModes::VREditing) \
	Flag(Visualize, FText(), .Group = SFG_Visualize) \
	Flag(Advanced, FText(), .DefaultOn = EShowFlagInitModes::None, .PresetModes = EShowFlagPresetModes::AdvancedFeature) \
	Flag(LitOnly, FText(), .PresetModes = EShowFlagPresetModes::OffWithDisableAdvancedFeatures | EShowFlagPresetModes::OffWithDisableFeaturesForUnlit) \
	FixedFlag(1, FixedAdvanced, FText(), .PresetModes = EShowFlagPresetModes::OffWithDisableAdvancedFeatures) \
	Flag(Enabled, FText())

UE_DEFINE_MODULAR_SHOW_FLAGS(FEngineShowFlagsTestModularFlags, EngineShowFlagsTestsModular, SFG_Developer, ENGINE_SHOW_FLAGS_TEST_MODULAR_FLAGS)

#define ENGINE_SHOW_FLAGS_TEST_LATE_MODULAR_FLAGS(Flag, FixedFlag) \
	Flag(Late, FText(), .PresetModes = EShowFlagPresetModes::OffWithDisableAdvancedFeatures)

// The LateModularFlags test registers this after it creates show flags
UE_DECLARE_MODULAR_SHOW_FLAGS(FEngineShowFlagsTestLateModularFlags, ENGINE_SHOW_FLAGS_TEST_LATE_MODULAR_FLAGS)

uint32 FEngineShowFlagsTestLateModularFlags::StorageOffset = MAX_uint32;
uint32 FEngineShowFlagsTestLateModularFlags::FirstFlagIndex = MAX_uint32;

TEST_CASE("RenderScene::EngineShowFlags::ModularFlags","[RenderScene][Smoke]")
{
	const int32 FoundFirstIndex = FEngineShowFlags::FindIndexByName(TEXT("EngineShowFlagsTestsModularFirst"));
	REQUIRE(FoundFirstIndex >= (int32)FEngineShowFlags::SF_FirstModularFlag);
	const uint32 FirstIndex = (uint32)FoundFirstIndex;

	SECTION("Entries set their defaults and groups")
	{
		FEngineShowFlags Game(ESFIM_Game);
		const FEngineShowFlags Editor(ESFIM_Editor);
		const FEngineShowFlags All0(ESFIM_All0);

		CHECK(!Game.As<FEngineShowFlagsTestModularFlags>().EditorOnly);
		CHECK(Editor.As<FEngineShowFlagsTestModularFlags>().EditorOnly);
		CHECK(!All0.As<FEngineShowFlagsTestModularFlags>().First);

		Game.DisableAdvancedFeatures();
		Game.DisableFeaturesForUnlit();
		CHECK(Game.As<FEngineShowFlagsTestModularFlags>().First);

		CHECK(FEngineShowFlags::FindShowFlagGroup(TEXT("EngineShowFlagsTestsModularVisualize")) == SFG_Visualize);
	}

	SECTION("IndexOf gives the index of the registered name")
	{
		using FFlags = FEngineShowFlagsTestModularFlags;
		const auto IndexOfName = [](const TCHAR* Name) { return (uint32)FEngineShowFlags::FindIndexByName(Name); };

		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::First) == FirstIndex);
		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::Second) == IndexOfName(TEXT("EngineShowFlagsTestsModularSecond")));
		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::Fixed) == IndexOfName(TEXT("EngineShowFlagsTestsModularFixed")));
		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::EditorOnly) == IndexOfName(TEXT("EngineShowFlagsTestsModularEditorOnly")));
		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::Visualize) == IndexOfName(TEXT("EngineShowFlagsTestsModularVisualize")));
		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::Advanced) == IndexOfName(TEXT("EngineShowFlagsTestsModularAdvanced")));
		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::LitOnly) == IndexOfName(TEXT("EngineShowFlagsTestsModularLitOnly")));
		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::FixedAdvanced) == IndexOfName(TEXT("EngineShowFlagsTestsModularFixedAdvanced")));
		CHECK((uint32)FFlags::IndexOf(FFlags::EIndex::Enabled) == IndexOfName(TEXT("EngineShowFlagsTestsModular")));
	}

	SECTION("The Enabled member registers as the bare prefix")
	{
		const int32 EnabledIndex = FEngineShowFlags::FindIndexByName(TEXT("EngineShowFlagsTestsModular"));
		FEngineShowFlags Flags(ESFIM_Game);

		REQUIRE(EnabledIndex != INDEX_NONE);
		CHECK(FEngineShowFlags::FindIndexByName(TEXT("EngineShowFlagsTestsModularEnabled")) == INDEX_NONE);

		Flags.SetSingleFlag((uint32)EnabledIndex, false /*bSet*/);
		CHECK(!Flags.As<FEngineShowFlagsTestModularFlags>().Enabled);
	}

	SECTION("A flag found by name reads and writes like its index")
	{
		static FShowFlagByName ByName(TEXT("EngineShowFlagsTestsModularFirst"));
		static FShowFlagByName Missing(TEXT("EngineShowFlagsTestsModularMissing"));
		FEngineShowFlags Flags(ESFIM_Game);

		CHECK(ByName.GetIndex() == (int32)FirstIndex);
		CHECK(ByName.Get(Flags));

		ByName.Set(Flags, false /*bValue*/);
		CHECK(!Flags.As<FEngineShowFlagsTestModularFlags>().First);

		Missing.Set(Flags, true /*bValue*/);
		CHECK(!Missing.Get(Flags));
	}

	SECTION("Fixed flags read their value, and can change outside optimized Shipping builds")
	{
		FEngineShowFlags Flags(ESFIM_Game);
		const uint32 FixedIndex = (uint32)FEngineShowFlags::FindIndexByName(TEXT("EngineShowFlagsTestsModularFixed"));

		CHECK(Flags.As<FEngineShowFlagsTestModularFlags>().Fixed);
		CHECK(Flags.GetSingleFlag(FixedIndex));

		Flags.SetSingleFlag(FixedIndex, false /*bSet*/);
		CHECK(Flags.As<FEngineShowFlagsTestModularFlags>().Fixed == bool(UE_BUILD_OPTIMIZED_SHOWFLAGS));
	}

	SECTION("Name and index tooling reaches modular show flags")
	{
		FEngineShowFlags Flags(ESFIM_Game);

		CHECK(FEngineShowFlags::FindNameByIndex(FirstIndex) == TEXT("EngineShowFlagsTestsModularFirst"));
		CHECK(FEngineShowFlags::FindShowFlagGroup(TEXT("EngineShowFlagsTestsModularFirst")) == SFG_Developer);

		// Menus show the flag names because the entries have empty display names
		FText DisplayName;
		CHECK(FEngineShowFlags::FindShowFlagDisplayName(TEXT("EngineShowFlagsTestsModularFirst"), DisplayName));
		CHECK(DisplayName.ToString() == TEXT("EngineShowFlagsTestsModularFirst"));

		CHECK(Flags.SetFromString(TEXT("EngineShowFlagsTestsModularFirst=0")));
		CHECK(!Flags.As<FEngineShowFlagsTestModularFlags>().First);
		CHECK(Flags.As<FEngineShowFlagsTestModularFlags>().Second);
		CHECK(Flags.ToString().Contains(TEXT("EngineShowFlagsTestsModularFirst=0")));
	}

	SECTION("Registering the flags again keeps their storage and indices")
	{
		const uint32 StorageOffset = FEngineShowFlagsTestModularFlags::StorageOffset;
		FEngineShowFlagsTestModularFlags::StorageOffset = MAX_uint32;
		FEngineShowFlagsTestModularFlags::FirstFlagIndex = MAX_uint32;
		FEngineShowFlags::RegisterModularShowFlags<FEngineShowFlagsTestModularFlags>(TEXT("EngineShowFlagsTestsModular"), SFG_Developer, FEngineShowFlagsTestModularFlagsRegistration::Entries);

		CHECK(FEngineShowFlagsTestModularFlags::StorageOffset == StorageOffset);
		CHECK(FEngineShowFlagsTestModularFlags::FirstFlagIndex == FirstIndex);
		CHECK(FEngineShowFlags::FindIndexByName(TEXT("EngineShowFlagsTestsModularSecond")) == int32(FirstIndex + 1));
	}

	SECTION("ShowFlag cvars force modular show flags")
	{
		IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ShowFlag.EngineShowFlagsTestsModularFirst"));
		REQUIRE(ConsoleVariable != nullptr);
		CHECK((ConsoleVariable->GetFlags() & ECVF_Cheat) != 0);

		SetShowFlagConsoleVariable(TEXT("EngineShowFlagsTestsModularFirst"), 0);
		FEngineShowFlags Forced0(ESFIM_Game);
		Forced0.ApplyForcedFlags();

		CHECK(!Forced0.As<FEngineShowFlagsTestModularFlags>().First);
		CHECK(Forced0.As<FEngineShowFlagsTestModularFlags>().Second);
		CHECK(!FEngineShowFlags::IsForceFlagSet(FirstIndex));

		// The flag starts on. A force-off mask left over from the cvar's previous value would turn it off
		SetShowFlagConsoleVariable(TEXT("EngineShowFlagsTestsModularFirst"), 2);
		FEngineShowFlags Unforced(ESFIM_Game);
		Unforced.ApplyForcedFlags();

		CHECK(Unforced.As<FEngineShowFlagsTestModularFlags>().First);
		CHECK(FEngineShowFlags::IsForceFlagSet(FirstIndex));
	}
}

TEST_CASE("RenderScene::EngineShowFlags::ModularFlagPresets","[RenderScene][Smoke]")
{
	FEngineShowFlags Flags(ESFIM_Game);
	const auto Modular = [&Flags]() -> const FEngineShowFlagsTestModularFlags& { return Flags.As<FEngineShowFlagsTestModularFlags>(); };
	REQUIRE(!Modular().Advanced);
	REQUIRE(Modular().LitOnly);

	SECTION("DisableAdvancedFeatures")
	{
		Flags.AsMutable<FEngineShowFlagsTestModularFlags>().Advanced = true;
		Flags.DisableAdvancedFeatures();

		CHECK(!Modular().Advanced);
		CHECK(!Modular().LitOnly);
		CHECK(Modular().FixedAdvanced == bool(UE_BUILD_OPTIMIZED_SHOWFLAGS));
		CHECK(Modular().First);
	}

	SECTION("EnableAdvancedFeatures")
	{
		Flags.AsMutable<FEngineShowFlagsTestModularFlags>().LitOnly = false;
		Flags.EnableAdvancedFeatures();

		CHECK(Modular().Advanced);
		CHECK(!Modular().LitOnly);
		CHECK(Modular().FixedAdvanced);
		CHECK(Modular().First);
	}

	SECTION("DisableFeaturesForUnlit")
	{
		FEngineShowFlags WithAtmosphere(ESFIM_Game);
		Flags.AsMutable<FEngineShowFlagsTestModularFlags>().Advanced = true;
		Flags.DisableFeaturesForUnlit();
		WithAtmosphere.DisableFeaturesForUnlit(true /*bAllowAtmosphere*/);

		CHECK(Modular().Advanced);
		CHECK(!Modular().LitOnly);
		CHECK(Modular().FixedAdvanced);
		CHECK(Modular().First);
		CHECK(!Flags.Atmosphere);
		CHECK(WithAtmosphere.Atmosphere);
		CHECK(!WithAtmosphere.As<FEngineShowFlagsTestModularFlags>().LitOnly);
	}

	SECTION("The last preset wins")
	{
		Flags.DisableAdvancedFeatures();
		Flags.EnableAdvancedFeatures();

		CHECK(Modular().Advanced);
		CHECK(!Modular().LitOnly);
	}
}

TEST_CASE("RenderScene::EngineShowFlags::LateModularFlags","[RenderScene][Smoke]")
{
	FEngineShowFlags Game(ESFIM_Game);
	FEngineShowFlags Preset(ESFIM_Game);
	const FEngineShowFlags All0(ESFIM_All0);
	Game.AsMutable<FEngineShowFlagsTestModularFlags>().Second = false;

	// Create the placeholder that ConsoleVariables.ini leaves for a cvar that registers after it loads
	IConsoleManager::Get().RegisterConsoleVariable(TEXT("ShowFlag.EngineShowFlagsTestsModularLate"), TEXT("0"), TEXT("IAmNoRealVariable"),
		(uint32)ECVF_Unregistered | (uint32)ECVF_CreatedFromIni | (uint32)ECVF_SetByConsoleVariablesIni);

	static FShowFlagByName LateByName(TEXT("EngineShowFlagsTestsModularLate"));
	CHECK(LateByName.GetIndex() == INDEX_NONE);

	using FModularFlagsType = FEngineShowFlagsTestLateModularFlags;
	static const FModularShowFlagEntry LateEntries[] = { ENGINE_SHOW_FLAGS_TEST_LATE_MODULAR_FLAGS(SHOWFLAG_MODULAR_ENTRY, SHOWFLAG_MODULAR_FIXED_ENTRY) };

	FEngineShowFlags::RegisterModularShowFlags<FEngineShowFlagsTestLateModularFlags>(TEXT("EngineShowFlagsTestsModular"), SFG_Developer, LateEntries);
	CHECK(LateByName.GetIndex() != INDEX_NONE);
	CHECK((int32)FEngineShowFlagsTestLateModularFlags::IndexOf(FEngineShowFlagsTestLateModularFlags::EIndex::Late) == LateByName.GetIndex());

	CHECK(FEngineShowFlagsTestLateModularFlags::StorageOffset >= FEngineShowFlagsTestModularFlags::StorageOffset + sizeof(FEngineShowFlagsTestModularFlags));

	CHECK(Game.As<FEngineShowFlagsTestLateModularFlags>().Late);
	CHECK(!All0.As<FEngineShowFlagsTestLateModularFlags>().Late);

	Preset.DisableAdvancedFeatures();
	CHECK(!Preset.As<FEngineShowFlagsTestLateModularFlags>().Late);

	Game.AsMutable<FEngineShowFlagsTestLateModularFlags>().Late = false;
	CHECK(!Game.As<FEngineShowFlagsTestLateModularFlags>().Late);
	CHECK(!Game.As<FEngineShowFlagsTestModularFlags>().Second);

	IConsoleVariable* LateConsoleVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ShowFlag.EngineShowFlagsTestsModularLate"));
	REQUIRE(LateConsoleVariable != nullptr);
	CHECK(LateConsoleVariable->GetInt() == 0);
	CHECK((LateConsoleVariable->GetFlags() & ECVF_Cheat) != 0);

	LateConsoleVariable->Set(2);
}

TEST_CASE("RenderScene::EngineShowFlags::LateCustomFlags","[RenderScene][Smoke]")
{
	FEngineShowFlags Flags(ESFIM_Game);
	FEngineShowFlags All0(ESFIM_All0);

	const FEngineShowFlags::ECustomShowFlag LateFlag = FEngineShowFlags::RegisterCustomShowFlag(TEXT("EngineShowFlagsTestsLateCustom"), true /*DefaultEnabled*/, SFG_Custom, FText());
	const uint32 LateIndex = FEngineShowFlags::SF_FirstCustom + (uint32)LateFlag;

	CHECK(Flags.GetSingleFlag(LateIndex));
	CHECK(!All0.GetSingleFlag(LateIndex));

	// Give the late flag its storage
	All0.ApplyForcedFlags();
	CHECK(!All0.GetSingleFlag(LateIndex));

	// A toggle turns the flag off with one click
	Flags.SetSingleFlag(LateIndex, !Flags.GetSingleFlag(LateIndex));
	CHECK(!Flags.GetSingleFlag(LateIndex));
}

TEST_CASE("RenderScene::EngineShowFlags::ApplyForcedFlags", "[RenderScene][Smoke]")
{
	// A host that boots Engine has registered them already
	if (!IConsoleManager::Get().FindConsoleVariable(TEXT("ShowFlag.Lighting")))
	{
		FEngineShowFlags::RegisterForceFlagConsoleVariables();
	}

	static TCustomShowFlag<> CustomFlag(TEXT("EngineShowFlagsTestsCustom"), true /*DefaultEnabled*/);

	SECTION("ShowFlag cvars force engine flags off and on")
	{
		SetShowFlagConsoleVariable(TEXT("Lighting"), 0);
		FEngineShowFlags Forced0(ESFIM_Game);
		Forced0.ApplyForcedFlags();
		CHECK(!Forced0.Lighting);

		SetShowFlagConsoleVariable(TEXT("Lighting"), 1);
		FEngineShowFlags Forced1(ESFIM_All0);
		Forced1.ApplyForcedFlags();
		CHECK(Forced1.Lighting);

		SetShowFlagConsoleVariable(TEXT("Lighting"), 2);
		FEngineShowFlags Unforced(ESFIM_All0);
		Unforced.ApplyForcedFlags();
		CHECK(!Unforced.Lighting);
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
