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
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/editor/api/v1/assistant/me"), TestMainUrl));
		TestTrue(
			TEXT("Query"),
			IsHostAccessTokenUrl(
				TEXT("https://dev.epicgames.com/editor/api/v1/assistant/v2/messages?conversation=1"), TestMainUrl));
		TestTrue(
			TEXT("SchemeAndHostCase"),
			IsHostAccessTokenUrl(TEXT("HTTPS://DEV.EpicGames.com/editor/api/v1/assistant/me"), TestMainUrl));
	});

	It(TEXT("refuses other paths on the service's host"), [this]() -> void
	{
		TestFalse(
			TEXT("OtherSite"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/community/api/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("Page"), IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/embed-view/assistant/"), TestMainUrl));
		TestFalse(
			TEXT("PrefixOfAnotherName"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/editor/api/v1/assistant-other/me"), TestMainUrl));
		TestFalse(
			TEXT("PathCase"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com/Editor/API/v1/assistant/me"), TestMainUrl));
		TestFalse(TEXT("NoPath"), IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com"), TestMainUrl));
	});

	It(TEXT("refuses other hosts"), [this]() -> void
	{
		TestFalse(
			TEXT("OtherHost"),
			IsHostAccessTokenUrl(TEXT("https://example.com/editor/api/v1/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("HostAsPrefix"),
			IsHostAccessTokenUrl(
				TEXT("https://dev.epicgames.com.example.com/editor/api/v1/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("HostAsUserInformation"),
			IsHostAccessTokenUrl(
				TEXT("https://dev.epicgames.com@example.com/editor/api/v1/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("HostAfterBackslash"),
			IsHostAccessTokenUrl(
				TEXT("https://example.com\\@dev.epicgames.com/editor/api/v1/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("HostInQuery"),
			IsHostAccessTokenUrl(
				TEXT("https://example.com/?https://dev.epicgames.com/editor/api/v1/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("Port"),
			IsHostAccessTokenUrl(TEXT("https://dev.epicgames.com:8443/editor/api/v1/assistant/me"), TestMainUrl));
	});

	It(TEXT("refuses a request that is not https"), [this]() -> void
	{
		TestFalse(
			TEXT("Http"),
			IsHostAccessTokenUrl(TEXT("http://dev.epicgames.com/editor/api/v1/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("File"), IsHostAccessTokenUrl(TEXT("file:///editor/api/v1/assistant/me"), TestMainUrl));
		TestFalse(TEXT("Empty"), IsHostAccessTokenUrl(FString(), TestMainUrl));
	});

	It(TEXT("allows the editor API on the main_url host"), [this]() -> void
	{
		const FString Url = TEXT("https://assistant.test.example/editor/api/v1/assistant/me");

		TestTrue(TEXT("MainUrlHost"), IsHostAccessTokenUrl(Url, TestMainUrl));
		TestFalse(
			TEXT("OtherPath"),
			IsHostAccessTokenUrl(TEXT("https://assistant.test.example/community/api/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("OtherHost"),
			IsHostAccessTokenUrl(TEXT("https://example.com/editor/api/v1/assistant/me"), TestMainUrl));
		TestFalse(
			TEXT("MainUrlNotHttps"),
			IsHostAccessTokenUrl(Url, TEXT("http://assistant.test.example/embed-view/assistant")));
		TestFalse(
			TEXT("MainUrlWithUserInformation"),
			IsHostAccessTokenUrl(Url, TEXT("https://user@assistant.test.example/embed-view/assistant")));
	});

	It(TEXT("trusts a main_url on the service's host or under edc-dev.net"), [this]() -> void
	{
		TestTrue(TEXT("ServiceHost"), IsTrustedMainUrl(TEXT("https://dev.epicgames.com/embed-view/assistant/")));
		TestTrue(TEXT("Stage"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net/embed-view/assistant")));
		TestTrue(TEXT("Review"), IsTrustedMainUrl(TEXT("https://dev.edc-dev.net/embed-view/assistant")));
		TestTrue(
			TEXT("LocalWithPort"), IsTrustedMainUrl(TEXT("https://localhost.edc-dev.net:4202/embed-view/assistant/")));
		TestTrue(TEXT("HostCase"), IsTrustedMainUrl(TEXT("HTTPS://Stage.EDC-Dev.net/embed-view/assistant")));
	});

	It(TEXT("does not trust any other main_url"), [this]() -> void
	{
		TestFalse(TEXT("OtherHost"), IsTrustedMainUrl(TestMainUrl));
		TestFalse(TEXT("Http"), IsTrustedMainUrl(TEXT("http://stage.edc-dev.net/embed-view/assistant")));
		TestFalse(TEXT("SuffixWithoutDot"), IsTrustedMainUrl(TEXT("https://evil-edc-dev.net/embed-view/assistant")));
		TestFalse(TEXT("DomainItself"), IsTrustedMainUrl(TEXT("https://edc-dev.net/embed-view/assistant")));
		TestFalse(TEXT("SuffixOnly"), IsTrustedMainUrl(TEXT("https://.edc-dev.net/embed-view/assistant")));
		TestFalse(
			TEXT("SuffixAsSubdomain"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net.example.com/embed-view/assistant")));
		TestFalse(
			TEXT("UserInformation"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net@example.com/embed-view/assistant")));
		TestFalse(TEXT("ServiceHostWithPort"), IsTrustedMainUrl(TEXT("https://dev.epicgames.com:8443/embed-view/assistant")));
		TestFalse(TEXT("ServiceHostAsPrefix"), IsTrustedMainUrl(TEXT("https://dev.epicgames.com.example.com/")));
		TestFalse(TEXT("Empty"), IsTrustedMainUrl(FString()));
	});

	It(TEXT("does not trust a main_url whose host or port the browser could read differently"), [this]() -> void
	{
		const TCHAR WithNul[] = TEXT("https://example.com\0.edc-dev.net/embed-view/assistant");
		TestFalse(TEXT("EmbeddedNul"), IsTrustedMainUrl(FString(FStringView(WithNul, UE_ARRAY_COUNT(WithNul) - 1))));
		TestFalse(TEXT("PercentEncoded"), IsTrustedMainUrl(TEXT("https://example.com%2e.edc-dev.net/embed-view/assistant")));
		TestFalse(TEXT("Space"), IsTrustedMainUrl(TEXT("https://example.com .edc-dev.net/embed-view/assistant")));
		TestFalse(TEXT("NonAsciiLetter"), IsTrustedMainUrl(TEXT("https://stag\u00E9.edc-dev.net/embed-view/assistant")));
		TestFalse(TEXT("DefaultPort"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net:443/embed-view/assistant")));
		TestFalse(TEXT("ServiceHostDefaultPort"), IsTrustedMainUrl(TEXT("https://dev.epicgames.com:443/embed-view/assistant")));
		TestFalse(TEXT("EmptyPort"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net:/embed-view/assistant")));
		TestFalse(TEXT("NonDigitPort"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net:42a/embed-view/assistant")));
		TestFalse(TEXT("SecondPort"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net:4202:1/embed-view/assistant")));
		TestFalse(TEXT("LeadingZeroPort"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net:04202/embed-view/assistant")));
		TestFalse(TEXT("DefaultPortWithZero"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net:0443/embed-view/assistant")));
		TestFalse(TEXT("PortOutOfRange"), IsTrustedMainUrl(TEXT("https://stage.edc-dev.net:70000/embed-view/assistant")));
	});
}

#endif
