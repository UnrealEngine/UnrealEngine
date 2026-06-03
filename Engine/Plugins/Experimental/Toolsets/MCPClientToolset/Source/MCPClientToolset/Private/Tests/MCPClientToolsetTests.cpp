// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "MCPClientToolset/MCPClientToolsetPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS

// Pure-logic coverage for the mid-session OAuth refresh gates. The HTTP orchestration itself
// has no injection seam and is covered by code review; these lock the decision predicates.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMCPClientToolsetIsUnauthorizedTest,
	"Editor.Plugins.MCPClientToolset.IsUnauthorized",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMCPClientToolsetIsUnauthorizedTest::RunTest(const FString& /*Parameters*/)
{
	using namespace UE::ToolsetRegistry::MCPClientToolsetPrivate;
	TestTrue(TEXT("401 is unauthorized"), IsUnauthorized(401));
	TestFalse(TEXT("200 is not unauthorized"), IsUnauthorized(200));
	TestFalse(TEXT("403 is not unauthorized"), IsUnauthorized(403));
	TestFalse(TEXT("500 is not unauthorized"), IsUnauthorized(500));
	TestFalse(TEXT("0 (no response) is not unauthorized"), IsUnauthorized(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMCPClientToolsetProactiveRefreshTest,
	"Editor.Plugins.MCPClientToolset.ShouldProactivelyRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMCPClientToolsetProactiveRefreshTest::RunTest(const FString& /*Parameters*/)
{
	using namespace UE::ToolsetRegistry::MCPClientToolsetPrivate;
	const FDateTime Now(2026, 6, 1, 12, 0, 0);
	const FTimespan Window = FTimespan::FromMinutes(5.0);

	TestFalse(TEXT("token valid for 1h is not refreshed"),
		ShouldProactivelyRefresh(Now + FTimespan::FromHours(1.0), Now, Window));
	TestTrue(TEXT("token expiring in 2m is refreshed"),
		ShouldProactivelyRefresh(Now + FTimespan::FromMinutes(2.0), Now, Window));
	TestTrue(TEXT("already-expired token is refreshed"),
		ShouldProactivelyRefresh(Now - FTimespan::FromMinutes(1.0), Now, Window));
	TestTrue(TEXT("token exactly at the window boundary is refreshed"),
		ShouldProactivelyRefresh(Now + Window, Now, Window));
	TestFalse(TEXT("token just outside the window is not refreshed"),
		ShouldProactivelyRefresh(Now + Window + FTimespan::FromSeconds(1.0), Now, Window));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
