// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Templates/UnrealTemplate.h"

#include "AIAssistantConfig.h"
#include "AIAssistantWebBrowserConfig.h"
#include "Tests/AIAssistantTestFlags.h"

using namespace UE::AIAssistant;

#if WITH_DEV_AUTOMATION_TESTS

static const FString MainUrl = TEXT("https://fake.url");
static const FString AllowedUrl = TEXT("https://another.fake.url");
static const FString AllowedUrlRegex = TEXT(R"regex(https://another\.fake\.url)regex");
static const FString BlockedUrl = TEXT("https://unvalidated.url");
static const FString AnotherBlockedUrl = TEXT("https://also.unvalidated.url");

static FWebBrowserConfig CreateTestConfig()
{
	FAIAssistantConfig Config;
	Config.MainUrl = MainUrl;
	Config.AllowedUrlRegexes.Add(AllowedUrlRegex);
	return FWebBrowserConfig(MoveTemp(Config));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserConfigTestOpenBrowserModeFromUrlEmbedded,
	"AI.Assistant.WebBrowserConfig.OpenBrowserModeFromUrlEmbedded",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserConfigTestOpenBrowserModeFromUrlEmbedded::RunTest(
	const FString& UnusedParameters)
{
	FWebBrowserConfig Config = CreateTestConfig();
	(void)TestEqual(
		TEXT("MainUrl"), Config.OpenBrowserModeFromUrl(MainUrl),
		EOpenBrowserMode::Embedded);
	(void)TestEqual(
		TEXT("AllowedUrl"), Config.OpenBrowserModeFromUrl(AllowedUrl),
		EOpenBrowserMode::Embedded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserConfigTestOpenBrowserModeFromUrlSystem,
	"AI.Assistant.WebBrowserConfig.OpenBrowserModeFromUrlSystem",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserConfigTestOpenBrowserModeFromUrlSystem::RunTest(
	const FString& UnusedParameters)
{
	FWebBrowserConfig Config = CreateTestConfig();
	(void)TestEqual(
		TEXT("BlockedUrl"), Config.OpenBrowserModeFromUrl(BlockedUrl),
		EOpenBrowserMode::System);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserConfigTestOpenBrowserModeFromNavigationEmbeddedNoRedirect,
	"AI.Assistant.WebBrowserConfig.OpenBrowserModeFromNavigationEmbeddedNoRedirect",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserConfigTestOpenBrowserModeFromNavigationEmbeddedNoRedirect::RunTest(
	const FString& UnusedParameters)
{
	FWebBrowserConfig Config = CreateTestConfig();
	(void)TestEqual(
		TEXT("AllowedUrl"),
		Config.OpenBrowserModeFromNavigation(AllowedUrl, false, TEXT("")),
		EOpenBrowserMode::Embedded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserConfigTestOpenBrowserModeFromNavigationSystemNoRedirect,
	"AI.Assistant.WebBrowserConfig.OpenBrowserModeFromNavigationSystemNoRedirect",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserConfigTestOpenBrowserModeFromNavigationSystemNoRedirect::RunTest(
	const FString& UnusedParameters)
{
	FWebBrowserConfig Config = CreateTestConfig();
	(void)TestEqual(
		TEXT("BlockedUrl"),
		Config.OpenBrowserModeFromNavigation(BlockedUrl, false, TEXT("")),
		EOpenBrowserMode::System);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserConfigTestOpenBrowserModeFromNavigationEmbeddedRedirect,
	"AI.Assistant.WebBrowserConfig.OpenBrowserModeFromNavigationEmbeddedRedirect",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserConfigTestOpenBrowserModeFromNavigationEmbeddedRedirect::RunTest(
	const FString& UnusedParameters)
{
	FWebBrowserConfig Config = CreateTestConfig();
	(void)TestEqual(
		TEXT("BlockedUrl"),
		Config.OpenBrowserModeFromNavigation(BlockedUrl, true, AllowedUrl),
		EOpenBrowserMode::Embedded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserConfigTestOpenBrowserModeFromNavigationSystemRedirect,
	"AI.Assistant.WebBrowserConfig.OpenBrowserModeFromNavigationSystemRedirect",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserConfigTestOpenBrowserModeFromNavigationSystemRedirect::RunTest(
	const FString& UnusedParameters)
{
	FWebBrowserConfig Config = CreateTestConfig();
	(void)TestEqual(
		TEXT("BlockedUrl"),
		Config.OpenBrowserModeFromNavigation(BlockedUrl, true, AnotherBlockedUrl),
		EOpenBrowserMode::System);
	return true;
}

#endif