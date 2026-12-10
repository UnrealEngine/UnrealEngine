// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharactersTestFixtures.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "MassCharacterSettings.h"
#include "MassEntityConfigAsset.h"

UE_DISABLE_OPTIMIZATION_SHIP

/** The fixture's own guarantees, which every other area relies on. */
namespace UE::MassCharacters::Tests::Harness
{

struct FHarnessAdvanceWorldTimeMovesWorldClockTest : FCharacterTestBase
{
	virtual bool InstantTest() override
	{
		const double StepSeconds = 0.25;
		const double TimeBefore = World->GetTimeSeconds();

		AdvanceWorldTime(StepSeconds);

		AITEST_EQUAL("The world clock is expected to move by the step", World->GetTimeSeconds(), TimeBefore + StepSeconds);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FHarnessAdvanceWorldTimeMovesWorldClockTest
	, "System.Mass.Characters.Harness.AdvanceWorldTimeMovesWorldClock", WorldTestFlags);


struct FHarnessEntityConfigsGuardRestoresSettingsTest : FAITestBase
{
	virtual bool InstantTest() override
	{
		const FSoftObjectPath SentinelPath(TEXT("/Engine/Transient.MassCharactersHarnessSentinelConfig"));
		UMassCharacterSettings* const Settings = GetMutableDefault<UMassCharacterSettings>();
		const TArray<TSoftObjectPtr<UMassEntityConfigAsset>> ProjectConfigs = Settings->CharacterEntityConfigsToRegister;

		Settings->CharacterEntityConfigsToRegister = { TSoftObjectPtr<UMassEntityConfigAsset>(SentinelPath) };
		bool bClearedWhileGuarded = false;
		{
			const FScopedCharacterEntityConfigsCleared Guard;
			bClearedWhileGuarded = Settings->CharacterEntityConfigsToRegister.IsEmpty();
		}
		const bool bSentinelRestored = Settings->CharacterEntityConfigsToRegister.Num() == 1
			&& Settings->CharacterEntityConfigsToRegister[0].ToSoftObjectPath() == SentinelPath;

		// Restored before asserting, so a failure leaves the project's settings as they were.
		Settings->CharacterEntityConfigsToRegister = ProjectConfigs;

		AITEST_TRUE("The guard is expected to clear the configs", bClearedWhileGuarded);
		AITEST_TRUE("The guard is expected to restore the configs it cleared", bSentinelRestored);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FHarnessEntityConfigsGuardRestoresSettingsTest, "System.Mass.Characters.Harness.EntityConfigsGuardRestoresSettings");


struct FHarnessFixtureClearsEntityConfigsWhileSetUpTest : FAITestBase
{
	virtual bool InstantTest() override
	{
		const FSoftObjectPath SentinelPath(TEXT("/Engine/Transient.MassCharactersHarnessSentinelConfig"));
		UMassCharacterSettings* const Settings = GetMutableDefault<UMassCharacterSettings>();
		const TArray<TSoftObjectPtr<UMassEntityConfigAsset>> ProjectConfigs = Settings->CharacterEntityConfigsToRegister;

		Settings->CharacterEntityConfigsToRegister = { TSoftObjectPtr<UMassEntityConfigAsset>(SentinelPath) };
		FCharacterTestBase Fixture;
		Fixture.SetTestRunner(GetTestRunner());
		const bool bSetUp = Fixture.SetUp();
		const bool bClearedWhileSetUp = Settings->CharacterEntityConfigsToRegister.IsEmpty();
		Fixture.TearDown();
		const TArray<TSoftObjectPtr<UMassEntityConfigAsset>> SentinelConfigs = { TSoftObjectPtr<UMassEntityConfigAsset>(SentinelPath) };
		const bool bSentinelRestored = Settings->CharacterEntityConfigsToRegister == SentinelConfigs;

		// Restored before asserting, so a failure leaves the project's settings as they were.
		Settings->CharacterEntityConfigsToRegister = ProjectConfigs;

		AITEST_TRUE("The fixture is expected to set up", bSetUp);
		AITEST_TRUE("SetUp is expected to clear the configs", bClearedWhileSetUp);
		AITEST_TRUE("TearDown is expected to restore the configs SetUp cleared", bSentinelRestored);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FHarnessFixtureClearsEntityConfigsWhileSetUpTest
	, "System.Mass.Characters.Harness.FixtureClearsEntityConfigsWhileSetUp", WorldTestFlags);


struct FHarnessFixtureLeavesNoWorldContextTest : FAITestBase
{
	virtual bool InstantTest() override
	{
		const int32 WorldContextsBefore = GEngine->GetWorldContexts().Num();

		FCharacterTestBase Fixture;
		Fixture.SetTestRunner(GetTestRunner());
		const bool bSetUp = Fixture.SetUp();
		const int32 WorldContextsDuring = GEngine->GetWorldContexts().Num();
		Fixture.TearDown();

		AITEST_TRUE("The fixture is expected to set up", bSetUp);
		AITEST_EQUAL("The fixture is expected to add one world context while set up", WorldContextsDuring, WorldContextsBefore + 1);
		AITEST_EQUAL("The fixture is expected to remove its world context in TearDown", GEngine->GetWorldContexts().Num(), WorldContextsBefore);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FHarnessFixtureLeavesNoWorldContextTest
	, "System.Mass.Characters.Harness.FixtureLeavesNoWorldContext", WorldTestFlags);

} // namespace UE::MassCharacters::Tests::Harness

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
