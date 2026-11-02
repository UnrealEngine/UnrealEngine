// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolSettingsCustomization.h"

#include "Internationalization/Text.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FModelContextProtocolSettingsCustomizationTests, "AIAssistant.ModelContextProtocol.SettingsCustomization", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolSettingsCustomizationTests)

void FModelContextProtocolSettingsCustomizationTests::Define()
{
	Describe("ResolveClientSelection", [this]()
	{
		It("should resolve every client selection", [this]()
		{
			const TOptional<EModelContextProtocolClient> ClaudeCode = FModelContextProtocolSettingsCustomization::ResolveClientSelection(EModelContextProtocolClientSelection::ClaudeCode);
			const TOptional<EModelContextProtocolClient> Codex = FModelContextProtocolSettingsCustomization::ResolveClientSelection(EModelContextProtocolClientSelection::Codex);
			const TOptional<EModelContextProtocolClient> Cursor = FModelContextProtocolSettingsCustomization::ResolveClientSelection(EModelContextProtocolClientSelection::Cursor);
			const TOptional<EModelContextProtocolClient> Gemini = FModelContextProtocolSettingsCustomization::ResolveClientSelection(EModelContextProtocolClientSelection::Gemini);
			const TOptional<EModelContextProtocolClient> VSCode = FModelContextProtocolSettingsCustomization::ResolveClientSelection(EModelContextProtocolClientSelection::VSCode);

			TestTrue("Should resolve Claude Code", ClaudeCode.IsSet() && ClaudeCode.GetValue() == EModelContextProtocolClient::ClaudeCode);
			TestTrue("Should resolve Codex", Codex.IsSet() && Codex.GetValue() == EModelContextProtocolClient::Codex);
			TestTrue("Should resolve Cursor", Cursor.IsSet() && Cursor.GetValue() == EModelContextProtocolClient::Cursor);
			TestTrue("Should resolve Gemini", Gemini.IsSet() && Gemini.GetValue() == EModelContextProtocolClient::Gemini);
			TestTrue("Should resolve VS Code", VSCode.IsSet() && VSCode.GetValue() == EModelContextProtocolClient::VSCode);
		});

		It("should not resolve aggregate or invalid selections", [this]()
		{
			TestFalse("Should not resolve All", FModelContextProtocolSettingsCustomization::ResolveClientSelection(EModelContextProtocolClientSelection::All).IsSet());
			TestFalse("Should not resolve an invalid value", FModelContextProtocolSettingsCustomization::ResolveClientSelection(static_cast<EModelContextProtocolClientSelection>(MAX_uint8)).IsSet());
		});
	});

	Describe("ResolveClientConfigurationConnection", [this]()
	{
		It("should use the active server connection", [this]()
		{
			const FModelContextProtocolSettingsCustomization::FClientConfigurationConnection ActiveConnection{ 9000, TEXT("/active") };
			const FModelContextProtocolSettingsCustomization::FClientConfigurationConnection Connection = FModelContextProtocolSettingsCustomization::ResolveClientConfigurationConnection(ActiveConnection, 8000, TEXT("/configured"));

			TestEqual("Should use the active port", Connection.Port, 9000u);
			TestEqual("Should use the active URL path", Connection.UrlPath, FString(TEXT("/active")));
		});

		It("should use the configured connection without an active server", [this]()
		{
			const FModelContextProtocolSettingsCustomization::FClientConfigurationConnection Connection = FModelContextProtocolSettingsCustomization::ResolveClientConfigurationConnection({}, 8000, TEXT("/configured"));

			TestEqual("Should use the configured port", Connection.Port, 8000u);
			TestEqual("Should use the configured URL path", Connection.UrlPath, FString(TEXT("/configured")));
		});
	});

	Describe("GetServerActionText", [this]()
	{
		It("should match the server state", [this]()
		{
			TestEqual("Should start a stopped server", FModelContextProtocolSettingsCustomization::GetServerActionText(false).BuildSourceString() /* UE59 compat: 5.8 has no FTextInspector::GetSourceStringRef */, FString(TEXT("Start Server")));
			TestEqual("Should stop a running server", FModelContextProtocolSettingsCustomization::GetServerActionText(true).BuildSourceString() /* UE59 compat: 5.8 has no FTextInspector::GetSourceStringRef */, FString(TEXT("Stop Server")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
