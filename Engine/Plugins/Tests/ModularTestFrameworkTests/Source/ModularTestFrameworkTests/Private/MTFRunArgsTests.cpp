// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFRunArgsTests.h"

#include "ModularTestRunArgsTestHook.h"
#include "ModularTestSuite.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFRunArgsTests)

void UMTFRunArgs_Parse::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_MODULAR_TEST_RUNNER && !UE_BUILD_SHIPPING
	using namespace UE::MTF;

	// One warning per unknown flag below: -Unknown, -Another and -Third
	AddExpectedMessage(TEXT("Unknown flag"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 3, /*bIsRegex=*/ false);

	{
		const FParsedRunArgsForTest Parsed = ParseRunArgsForTest({});
		TEST_ASSERT_EQUAL_STRING(TEXT("no args: no filter"), Parsed.TestNameFilter, FString());
		TEST_ASSERT_EQUAL_INT(TEXT("no args: no plugin names"), Parsed.PluginNames.Num(), 0);
		TEST_ASSERT_FALSE(TEXT("no args: dependencies off"), Parsed.bTestDependencies);
		TEST_ASSERT_FALSE(TEXT("no args: test order listing off"), Parsed.bListTestOrder);
		TEST_ASSERT_EQUAL_INT(TEXT("no args: one run"), Parsed.RunCount, 1);
		TEST_ASSERT_FALSE(TEXT("no args: no kept args"), Parsed.KeptArgs.IsSet());
	}

	{
		const FParsedRunArgsForTest Parsed = ParseRunArgsForTest({ TEXT("PluginA"), TEXT("-ModularTest.Filter=Foo"), TEXT("PluginB"), TEXT("-ModularTest.RunCount=3"), TEXT("-ModularTest.TestDependencies"), TEXT("-ModularTest.ListTestOrder") });
		TEST_ASSERT_EQUAL_STRING(TEXT("the filter is the text after the first '='"), Parsed.TestNameFilter, TEXT("Foo"));
		TEST_REQUIRE_TRUE(TEXT("names without a dash are plugin names"), Parsed.PluginNames.Num() == 2);
		TEST_ASSERT_EQUAL_STRING(TEXT("the first plugin name"), Parsed.PluginNames[0], TEXT("PluginA"));
		TEST_ASSERT_EQUAL_STRING(TEXT("the second plugin name"), Parsed.PluginNames[1], TEXT("PluginB"));
		TEST_ASSERT_TRUE(TEXT("-ModularTest.TestDependencies turns dependencies on"), Parsed.bTestDependencies);
		TEST_ASSERT_TRUE(TEXT("-ModularTest.ListTestOrder turns test order listing on"), Parsed.bListTestOrder);
		TEST_ASSERT_EQUAL_INT(TEXT("-ModularTest.RunCount=3 runs three times"), Parsed.RunCount, 3);
		TEST_ASSERT_FALSE(TEXT("known flags alone keep no args"), Parsed.KeptArgs.IsSet());
	}

	TEST_ASSERT_EQUAL_STRING(TEXT("a filter keeps the '=' signs after the first"), ParseRunArgsForTest({ TEXT("-ModularTest.Filter=a=b") }).TestNameFilter, TEXT("a=b"));
	TEST_ASSERT_EQUAL_INT(TEXT("a run count of 0 is raised to 1"), ParseRunArgsForTest({ TEXT("-ModularTest.RunCount=0") }).RunCount, 1);
	TEST_ASSERT_EQUAL_INT(TEXT("a negative run count is raised to 1"), ParseRunArgsForTest({ TEXT("-ModularTest.RunCount=-4") }).RunCount, 1);
	TEST_ASSERT_EQUAL_INT(TEXT("a run count that is not a number is raised to 1"), ParseRunArgsForTest({ TEXT("-ModularTest.RunCount=abc") }).RunCount, 1);

	// Unknown flags are skipped and warned about (the three expected warnings above), and add no plugin name
	const FParsedRunArgsForTest Unknown = ParseRunArgsForTest({ TEXT("-Unknown"), TEXT("-Another=1"), TEXT("PluginA"), TEXT("-Third") });
	TEST_REQUIRE_TRUE(TEXT("unknown flags add no plugin name"), Unknown.PluginNames.Num() == 1);
	TEST_ASSERT_EQUAL_STRING(TEXT("the plugin name next to unknown flags"), Unknown.PluginNames[0], TEXT("PluginA"));
	TEST_ASSERT_FALSE(TEXT("unknown flags keep no args by default"), Unknown.KeptArgs.IsSet());
#else
	MarkSkipped(TEXT("the test runner is not built in this configuration"));
#endif
}

void UMTFRunArgs_KeepRunArgs::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_MODULAR_TEST_RUNNER && !UE_BUILD_SHIPPING
	using namespace UE::MTF;

	// A kept flag is never an unknown one, so no warning is expected anywhere below

	{
		const FParsedRunArgsForTest Parsed = ParseRunArgsForTest({ TEXT("-ModularTest.KeepRunArgs") });
		TEST_REQUIRE_TRUE(TEXT("the switch alone sets the kept args"), Parsed.KeptArgs.IsSet());
		TEST_ASSERT_EQUAL_STRING(TEXT("the switch is kept itself"), Parsed.KeptArgs.GetValue(), TEXT("-ModularTest.KeepRunArgs"));
	}

	{
		const FParsedRunArgsForTest Parsed = ParseRunArgsForTest({ TEXT("-Alpha=1"), TEXT("PluginA"), TEXT("-ModularTest.KeepRunArgs"), TEXT("-Beta"), TEXT("-ModularTest.Filter=Foo") });
		TEST_REQUIRE_TRUE(TEXT("with the switch the args are kept"), Parsed.KeptArgs.IsSet());
		TEST_ASSERT_EQUAL_STRING(TEXT("every -flag is kept in order, known ones too, and plugin names are not"), Parsed.KeptArgs.GetValue(), TEXT("-Alpha=1 -ModularTest.KeepRunArgs -Beta -ModularTest.Filter=Foo"));
		TEST_ASSERT_EQUAL_STRING(TEXT("known flags still work with the switch"), Parsed.TestNameFilter, TEXT("Foo"));
		TEST_REQUIRE_TRUE(TEXT("plugin names still work with the switch"), Parsed.PluginNames.Num() == 1);
		TEST_ASSERT_EQUAL_STRING(TEXT("the plugin name with the switch"), Parsed.PluginNames[0], TEXT("PluginA"));
	}

	// The console drops the quotes of a whole quoted token, so a value with a blank is quoted again
	TEST_ASSERT_EQUAL_STRING(TEXT("a value with a blank is quoted again"), ParseRunArgsForTest({ TEXT("-ModularTest.KeepRunArgs"), TEXT("-Key=a b") }).KeptArgs.GetValue(), TEXT("-ModularTest.KeepRunArgs -Key=\"a b\""));
	TEST_ASSERT_EQUAL_STRING(TEXT("a value already quoted stays as it is"), ParseRunArgsForTest({ TEXT("-ModularTest.KeepRunArgs"), TEXT("-Key=\"a b\"") }).KeptArgs.GetValue(), TEXT("-ModularTest.KeepRunArgs -Key=\"a b\""));
	TEST_ASSERT_EQUAL_STRING(TEXT("a value without a blank stays as it is"), ParseRunArgsForTest({ TEXT("-ModularTest.KeepRunArgs"), TEXT("-Key=ab") }).KeptArgs.GetValue(), TEXT("-ModularTest.KeepRunArgs -Key=ab"));
	TEST_ASSERT_EQUAL_STRING(TEXT("only the first '=' splits name and value"), ParseRunArgsForTest({ TEXT("-ModularTest.KeepRunArgs"), TEXT("-Key=a=b c") }).KeptArgs.GetValue(), TEXT("-ModularTest.KeepRunArgs -Key=\"a=b c\""));
	TEST_ASSERT_EQUAL_STRING(TEXT("a flag with no value but a blank is not quoted"), ParseRunArgsForTest({ TEXT("-ModularTest.KeepRunArgs"), TEXT("-Flag with blank") }).KeptArgs.GetValue(), TEXT("-ModularTest.KeepRunArgs -Flag with blank"));
#else
	MarkSkipped(TEXT("the test runner is not built in this configuration"));
#endif
}
