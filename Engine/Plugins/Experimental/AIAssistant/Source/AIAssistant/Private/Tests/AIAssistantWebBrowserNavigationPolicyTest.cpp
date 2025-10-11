// Copyright Epic Games, Inc. All Rights Reserved.

#include "IWebBrowserWindow.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

#include "AIAssistantConfig.h"
#include "AIAssistantWebBrowserNavigationPolicy.h"
#include "AIAssistantWebBrowserConfig.h"
#include "Tests/AIAssistantTestFlags.h"

using namespace UE::AIAssistant;

#if WITH_DEV_AUTOMATION_TESTS

static TSharedRef<FWebBrowserConfig> CreateWebBrowserConfig()
{
	FAIAssistantConfig Config;
	Config.MainUrl = FAIAssistantConfig::DefaultMainUrl;
	Config.AllowedUrlRegexes = FAIAssistantConfig::DefaultAllowedUrlRegexes;
	return MakeShared<FWebBrowserConfig>(MoveTemp(Config));
}

static FWebNavigationRequest CreateWebNavigationRequest()
{
	FWebNavigationRequest Request;
	Request.bIsRedirect = false;
	Request.bIsMainFrame = true;
	Request.bIsExplicitTransition = false;
	Request.TransitionSource = EWebTransitionSource::Link;
	Request.TransitionSourceQualifier = EWebTransitionSourceQualifier::Unknown;
	return Request;
}

static FWebNavigationRequest CreateWebNavigationRequestForRedirect()
{
	FWebNavigationRequest Request = CreateWebNavigationRequest();
	Request.bIsRedirect = true;
	return Request;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserNavigationPolicyTestIsMainUrlOnInit,
	"AI.Assistant.WebBrowserNavigationPolicy.IsMainUrlOnInit",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserNavigationPolicyTestIsMainUrlOnInit::RunTest(
	const FString& UnusedParameters)
{
	FWebBrowserNavigationPolicy NavigationPolicy(CreateWebBrowserConfig());
	(void)TestFalse(TEXT("CurrentIsNotMainUrl"), NavigationPolicy.IsCurrentUrlMainUrl());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserNavigationPolicyTestHasOpenedUrlChangedOnInit,
	"AI.Assistant.WebBrowserNavigationPolicy.HasOpenedUrlChangedOnInit",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserNavigationPolicyTestHasOpenedUrlChangedOnInit::RunTest(
	const FString& UnusedParameters)
{
	FWebBrowserNavigationPolicy NavigationPolicy(CreateWebBrowserConfig());
	(void)TestFalse(TEXT("OpenedUrlHasNotChanged"), NavigationPolicy.HasOpenedUrlChanged());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserNavigationPolicyTestUpdateToMainUrl,
	"AI.Assistant.WebBrowserNavigationPolicy.UpdateToMainUrl",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserNavigationPolicyTestUpdateToMainUrl::RunTest(
	const FString& UnusedParameters)
{
	auto Config = CreateWebBrowserConfig();
	FWebBrowserNavigationPolicy NavigationPolicy(Config);
	(void)TestEqual(
		TEXT("UseEmbeddedBrowser"),
		NavigationPolicy.Update(Config->MainUrl, CreateWebNavigationRequest()),
		EOpenBrowserMode::Embedded);
	(void)TestTrue(TEXT("CurrentIsMainUrl"), NavigationPolicy.IsCurrentUrlMainUrl());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserNavigationPolicyTestUpdateToChildOfMainUrl,
	"AI.Assistant.WebBrowserNavigationPolicy.UpdateToChildOfMainUrl",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserNavigationPolicyTestUpdateToChildOfMainUrl::RunTest(
	const FString& UnusedParameters)
{
	auto Config = CreateWebBrowserConfig();
	FWebBrowserNavigationPolicy NavigationPolicy(Config);
	(void)TestEqual(
		TEXT("UseEmbeddedBrowser"),
		NavigationPolicy.Update(
			Config->MainUrl + TEXT("/another/page"), CreateWebNavigationRequest()),
		EOpenBrowserMode::Embedded);
	(void)TestTrue(TEXT("CurrentIsMainUrl"), NavigationPolicy.IsCurrentUrlMainUrl());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserNavigationPolicyTestUpdateToEmbeddedRedirect,
	"AI.Assistant.WebBrowserNavigationPolicy.UpdateToEmbeddedRedirect",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserNavigationPolicyTestUpdateToEmbeddedRedirect::RunTest(
	const FString& UnusedParameters)
{
	auto Config = CreateWebBrowserConfig();
	FWebBrowserNavigationPolicy NavigationPolicy(Config);
	(void)NavigationPolicy.Update(Config->MainUrl, CreateWebNavigationRequest());
	(void)TestEqual(
		TEXT("UseEmbeddedBrowser"),
		NavigationPolicy.Update(TEXT("https://a.random.url"), CreateWebNavigationRequestForRedirect()),
		EOpenBrowserMode::Embedded);
	(void)TestFalse(TEXT("IsNotMainUrl"), NavigationPolicy.IsCurrentUrlMainUrl());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserNavigationPolicyTestUpdateToSystem,
	"AI.Assistant.WebBrowserNavigationPolicy.UpdateToSystem",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserNavigationPolicyTestUpdateToSystem::RunTest(
	const FString& UnusedParameters)
{
	auto Config = CreateWebBrowserConfig();
	FWebBrowserNavigationPolicy NavigationPolicy(Config);
	(void)NavigationPolicy.Update(Config->MainUrl, CreateWebNavigationRequest());
	(void)TestEqual(
		TEXT("UseSystemBrowser"),
		NavigationPolicy.Update(
			TEXT("https://another.random.url"),
			CreateWebNavigationRequest()),
		EOpenBrowserMode::System);
	(void)TestTrue(TEXT("IsStillMainUrl"), NavigationPolicy.IsCurrentUrlMainUrl());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserNavigationPolicyTestHasOpenedUrlChangedModified,
	"AI.Assistant.WebBrowserNavigationPolicy.HasOpenedUrlChangedModified",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserNavigationPolicyTestHasOpenedUrlChangedModified::RunTest(
	const FString& UnusedParameters)
{
	auto Config = CreateWebBrowserConfig();
	FWebBrowserNavigationPolicy NavigationPolicy(Config);
	(void)NavigationPolicy.Update(Config->MainUrl, CreateWebNavigationRequest());
	(void)TestTrue(TEXT("HasChanged"), NavigationPolicy.HasOpenedUrlChanged());
	(void)NavigationPolicy.Update(TEXT("https://a.random.url"), CreateWebNavigationRequest());
	(void)TestTrue(TEXT("HasChanged"), NavigationPolicy.HasOpenedUrlChanged());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebBrowserNavigationPolicyTestHasOpenedUrlChangedUnmodified,
	"AI.Assistant.WebBrowserNavigationPolicy.HasOpenedUrlChangedUnmodified",
	AIAssistantTest::Flags);

bool FAIAssistantWebBrowserNavigationPolicyTestHasOpenedUrlChangedUnmodified::RunTest(
	const FString& UnusedParameters)
{
	auto Config = CreateWebBrowserConfig();
	FWebBrowserNavigationPolicy NavigationPolicy(Config);
	(void)NavigationPolicy.Update(Config->MainUrl, CreateWebNavigationRequest());
	(void)NavigationPolicy.Update(Config->MainUrl, CreateWebNavigationRequest());
	(void)TestFalse(TEXT("HasNotChanged"), NavigationPolicy.HasOpenedUrlChanged());
	return true;
}

#endif