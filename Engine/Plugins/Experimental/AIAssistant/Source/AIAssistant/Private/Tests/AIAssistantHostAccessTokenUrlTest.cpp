// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"

#include "AIAssistantHostAccessTokenUrl.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

BEGIN_DEFINE_SPEC(FAIAssistantHostAccessTokenUrlTest,
	"AIAssistant.Assistant.HostAccessTokenUrl",
	AIAssistantTest::Flags)

	// A main_url on a made-up test host.
	const FString TestMainUrl = TEXT("https://assistant.test.example/embed-view/assistant");
END_DEFINE_SPEC(FAIAssistantHostAccessTokenUrlTest)

void FAIAssistantHostAccessTokenUrlTest::Define()
{
	It(TEXT("allows the editor API on the service's host"), [this]() -> void
	{
		TestTrue(
			TEXT("Me"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/editor/api/v1/assistant/me"), TestMainUrl, false));
		TestTrue(
			TEXT("Query"),
			IsHostAccessTokenUrl(
				TEXT("https://dev.epicgames.com/editor/api/v1/assistant/v2/messages?conversation=1"), TestMainUrl, false));
		TestTrue(
			TEXT("SchemeAndHostCase"),
			IsHostAccessTokenUrl(TEXT("HTTPS://DEV.EpicGames.com/editor/api/v1/assistant/me"), TestMainUrl, false));
	});

	It(TEXT("refuses other paths on the service's host"), [this]() -> void
	{
		TestFalse(
			TEXT("OtherSite"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/community/api/assistant/me"), TestMainUrl, false));
		TestFalse(
			TEXT("Page"), IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/embed-view/assistant/"), TestMainUrl, false));
		TestFalse(
			TEXT("PrefixOfAnotherName"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/editor/api/v1/assistant-other/me"), TestMainUrl, false));
		TestFalse(
			TEXT("PathCase"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/Editor/API/v1/assistant/me"), TestMainUrl, false));
		TestFalse(TEXT("NoPath"), IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com"), TestMainUrl, false));
	});

	It(TEXT("refuses other hosts"), [this]() -> void
	{
		TestFalse(
			TEXT("OtherHost"),
			IsHostAccessTokenUrl(TEXT("https://example.com/editor/api/v1/assistant/me"), TestMainUrl, false));
		TestFalse(
			TEXT("HostAsPrefix"),
			IsHostAccessTokenUrl(
				TEXT("https://dev.epicgames.com.example.com/editor/api/v1/assistant/me"), TestMainUrl, false));
		TestFalse(
			TEXT("HostAsUserInformation"),
			IsHostAccessTokenUrl(
				TEXT("https://dev.epicgames.com@example.com/editor/api/v1/assistant/me"), TestMainUrl, false));
		TestFalse(
			TEXT("HostAfterBackslash"),
			IsHostAccessTokenUrl(
				TEXT("https://example.com\\@dev.epicgames.com/editor/api/v1/assistant/me"), TestMainUrl, false));
		TestFalse(
			TEXT("HostInQuery"),
			IsHostAccessTokenUrl(
				TEXT("https://example.com/?https://dev.epicgames.com/editor/api/v1/assistant/me"), TestMainUrl, false));
		TestFalse(
			TEXT("Port"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com:8443/editor/api/v1/assistant/me"), TestMainUrl, false));
	});

	It(TEXT("refuses a request that is not https"), [this]() -> void
	{
		TestFalse(
			TEXT("Http"),
			IsHostAccessTokenUrl(TEXT("http://dev.epicgames.com/editor/api/v1/assistant/me"), TestMainUrl, false));
		TestFalse(
			TEXT("File"), IsHostAccessTokenUrl(TEXT("file:///editor/api/v1/assistant/me"), TestMainUrl, false));
		TestFalse(TEXT("Empty"), IsHostAccessTokenUrl(FString(), TestMainUrl, false));
	});

	It(TEXT("allows the editor API on the main_url host only when told to"), [this]() -> void
	{
		const FString Url = TEXT("https://assistant.test.example/editor/api/v1/assistant/me");

		TestTrue(TEXT("Allowed"), IsHostAccessTokenUrl(Url, TestMainUrl, true));
		TestFalse(TEXT("NotAllowed"), IsHostAccessTokenUrl(Url, TestMainUrl, false));
		TestFalse(
			TEXT("OtherPath"),
			IsHostAccessTokenUrl(TEXT("https://assistant.test.example/community/api/assistant/me"), TestMainUrl, true));
		TestFalse(
			TEXT("OtherHost"),
			IsHostAccessTokenUrl(TEXT("https://example.com/editor/api/v1/assistant/me"), TestMainUrl, true));
		TestFalse(
			TEXT("MainUrlNotHttps"),
			IsHostAccessTokenUrl(Url, TEXT("http://assistant.test.example/embed-view/assistant"), true));
		TestFalse(
			TEXT("MainUrlWithUserInformation"),
			IsHostAccessTokenUrl(Url, TEXT("https://user@assistant.test.example/embed-view/assistant"), true));
	});
}

#endif
