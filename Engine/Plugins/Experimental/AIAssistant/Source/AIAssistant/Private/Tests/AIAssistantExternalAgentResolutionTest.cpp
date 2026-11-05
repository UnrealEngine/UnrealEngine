// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"

#include "AIAssistantConfig.h"
#include "AIAssistantCurrentConfig.h"
#include "AIAssistantExternalAgentMode.h"
#include "AIAssistantExternalAgentResolution.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

BEGIN_DEFINE_SPEC(FAIAssistantExternalAgentResolutionTest,
	"AIAssistant.Assistant.ExternalAgentResolution",
	AIAssistantTest::Flags)

	static FConfig MakeConfig(const FString& MainUrl, const TCHAR* AgentCommand = nullptr)
	{
		FConfig Config;
		Config.MainUrl = MainUrl;
		if (AgentCommand)
		{
			Config.Agent.Emplace().Command = AgentCommand;
		}
		return Config;
	}

	static FString DescribeAgent(const FConfig& Config)
	{
		return Config.Agent.IsSet()
			? Config.Agent->Command + TEXT(" [") + FString::Join(Config.Agent->Arguments, TEXT(", ")) + TEXT("]")
			: TEXT("unset");
	}

	const FExternalAgentLaunch SettingsAgent{TEXT("C:/bin/opencode.exe"), {TEXT("acp")}};
END_DEFINE_SPEC(FAIAssistantExternalAgentResolutionTest)

void FAIAssistantExternalAgentResolutionTest::Define()
{
	Describe(TEXT("ResolveExternalAgent"), [this]() -> void
	{
		It(TEXT("Uses a file that names an agent as it is, with its mode parameter"), [this]() -> void
		{
			const FConfig Config = ResolveExternalAgent(
				MakeConfig(TEXT("https://assistant.example/a/?externalAgent=1"), TEXT("file-agent")), SettingsAgent);
			TestEqual(TEXT("main_url"), Config.MainUrl, TEXT("https://assistant.example/a/?externalAgent=1"));
			TestEqual(TEXT("Agent"), DescribeAgent(Config), TEXT("file-agent []"));
			TestTrue(TEXT("Bridge"), IsAgentProcessHostEnabled(Config));
		});

		It(TEXT("Turns the mode on for a file that names an agent without the mode parameter"), [this]() -> void
		{
			const FConfig Config = ResolveExternalAgent(
				MakeConfig(TEXT("https://assistant.example/a/"), TEXT("file-agent")), SettingsAgent);
			TestEqual(TEXT("main_url"), Config.MainUrl, TEXT("https://assistant.example/a/?externalAgent=1"));
			TestEqual(TEXT("Agent"), DescribeAgent(Config), TEXT("file-agent []"));
			TestTrue(TEXT("Bridge"), IsAgentProcessHostEnabled(Config));
		});

		It(TEXT("Keeps a main_url that already asks for the mode as written"), [this]() -> void
		{
			const FConfig Config = ResolveExternalAgent(
				MakeConfig(TEXT("https://assistant.example/a/?externalAgent=1&sig=abc"), TEXT("file-agent")), SettingsAgent);
			TestEqual(TEXT("main_url"), Config.MainUrl, TEXT("https://assistant.example/a/?externalAgent=1&sig=abc"));
		});

		It(TEXT("Leaves the mode off for an agent on a main_url that cannot use agents"), [this]() -> void
		{
			const FConfig Config = ResolveExternalAgent(
				MakeConfig(TEXT("http://assistant.example/a/?externalAgent=1"), TEXT("file-agent")), SettingsAgent);
			TestEqual(TEXT("main_url"), Config.MainUrl, TEXT("http://assistant.example/a/"));
			TestFalse(TEXT("Bridge"), IsAgentProcessHostEnabled(Config));
		});

		It(TEXT("Removes the mode parameter when neither the file nor the settings name an agent"), [this]() -> void
		{
			const FConfig Config = ResolveExternalAgent(
				MakeConfig(TEXT("https://assistant.example/a/?externalAgent=1&x=2")), {});
			TestEqual(TEXT("main_url"), Config.MainUrl, TEXT("https://assistant.example/a/?x=2"));
			TestEqual(TEXT("Agent"), DescribeAgent(Config), TEXT("unset"));
		});

		It(TEXT("Runs the settings agent and turns the mode on when the file names no agent"), [this]() -> void
		{
			const FConfig Config = ResolveExternalAgent(MakeConfig(FConfig::DefaultMainUrl), SettingsAgent);
			TestEqual(TEXT("main_url"), Config.MainUrl, FConfig::DefaultMainUrl + TEXT("?externalAgent=1"));
			TestEqual(TEXT("Agent"), DescribeAgent(Config), TEXT("C:/bin/opencode.exe [acp]"));
			TestTrue(TEXT("Bridge"), IsAgentProcessHostEnabled(Config));
		});

		It(TEXT("Overrides a file mode parameter that turns the mode off"), [this]() -> void
		{
			const FConfig Config = ResolveExternalAgent(
				MakeConfig(TEXT("https://assistant.example/a/?externalAgent=0")), SettingsAgent);
			TestEqual(TEXT("main_url"), Config.MainUrl, TEXT("https://assistant.example/a/?externalAgent=1"));
			TestTrue(TEXT("Bridge"), IsAgentProcessHostEnabled(Config));
		});
	});

	Describe(TEXT("SetExternalAgentModeUrlParameter"), [this]() -> void
	{
		It(TEXT("Leaves a URL without the parameter unchanged when disabling"), [this]() -> void
		{
			for (const TCHAR* Url : {
				TEXT("https://assistant.example/a/"),
				TEXT("https://assistant.example/a/?"),
				TEXT("https://assistant.example/a/?x=1&&y#externalAgent=1"),
				TEXT("https://assistant.example/a/?externalagent=1")})
			{
				TestEqual(Url, SetExternalAgentModeUrlParameter(Url, false), FString(Url));
			}
		});

		It(TEXT("Adds the parameter before the fragment"), [this]() -> void
		{
			const TPair<const TCHAR*, const TCHAR*> Cases[] = {
				{TEXT("https://assistant.example/a/"), TEXT("https://assistant.example/a/?externalAgent=1")},
				{TEXT("https://assistant.example/a"), TEXT("https://assistant.example/a?externalAgent=1")},
				{TEXT("https://assistant.example/a/?x=1"), TEXT("https://assistant.example/a/?x=1&externalAgent=1")},
				{TEXT("https://assistant.example/a/#f?externalAgent=0"),
					TEXT("https://assistant.example/a/?externalAgent=1#f?externalAgent=0")},
			};
			for (const TPair<const TCHAR*, const TCHAR*>& Case : Cases)
			{
				TestEqual(Case.Key, SetExternalAgentModeUrlParameter(Case.Key, true), FString(Case.Value));
			}
		});

		It(TEXT("Replaces every existing value, including an encoded name"), [this]() -> void
		{
			TestEqual(
				TEXT("Enable"),
				SetExternalAgentModeUrlParameter(
					TEXT("https://assistant.example/a/?externalAgent=0&x=1&external%41gent=false#f"), true),
				FString(TEXT("https://assistant.example/a/?x=1&externalAgent=1#f")));
			TestEqual(
				TEXT("Disable"),
				SetExternalAgentModeUrlParameter(
					TEXT("https://assistant.example/a/?externalAgent&external%41gent=1#f"), false),
				FString(TEXT("https://assistant.example/a/#f")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
