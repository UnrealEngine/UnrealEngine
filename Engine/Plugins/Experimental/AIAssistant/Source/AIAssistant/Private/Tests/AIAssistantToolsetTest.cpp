// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "AIAssistantToolset.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS


BEGIN_DEFINE_SPEC(FAssistantToolsetSpec, "AI.Assistant.Toolset", AIAssistantTest::Flags)
	FString ProjectPrompt;
	FString UserPrompt;	
END_DEFINE_SPEC(FAssistantToolsetSpec)

void FAssistantToolsetSpec::Define()
{
	BeforeEach([this]()
	{
		const UAIAssistantContextProject* ProjectSettings = GetDefault<UAIAssistantContextProject>();
		if (ProjectSettings)
		{
			ProjectPrompt = ProjectSettings->Prompt;
		}
		const UAIAssistantContextUser* UserSettings = GetDefault<UAIAssistantContextUser>();
		if (UserSettings)
		{
			UserPrompt = UserSettings->Prompt;
		}
	});

	AfterEach([this]()
	{
		UAIAssistantContextProject* ProjectSettings = GetMutableDefault<UAIAssistantContextProject>();
		if (ProjectSettings)
		{
			ProjectSettings->Prompt = ProjectPrompt;
		}
		ProjectPrompt.Empty();
		UAIAssistantContextUser* UserSettings = GetMutableDefault<UAIAssistantContextUser>();
		if (UserSettings)
		{
			UserSettings->Prompt = UserPrompt;
		}
		UserPrompt.Empty();
	});

	It("Returns project context.", [this]()
	{
		UAIAssistantContextProject* ProjectSettings = GetMutableDefault<UAIAssistantContextProject>();
		ProjectSettings->Prompt = FString(TEXT("Foo bar"));

		FString Context = UAIAssistantToolset::GetProjectContext();
		TestEqual(TEXT("Context"), Context, FString(TEXT("Foo bar")));
	});

	It("Returns user context.", [this]()
	{
		UAIAssistantContextUser* UserSettings = GetMutableDefault<UAIAssistantContextUser>();
		UserSettings->Prompt = FString(TEXT("Bish bosh"));

		FString Context = UAIAssistantToolset::GetProjectContext();
		TestEqual(TEXT("Context"), Context, FString(TEXT("Bish bosh")));
	});

	It("Returns project and user context.", [this]()
	{
		UAIAssistantContextProject* ProjectSettings = GetMutableDefault<UAIAssistantContextProject>();
		ProjectSettings->Prompt = FString(TEXT("Foo bar"));

		UAIAssistantContextUser* UserSettings = GetMutableDefault<UAIAssistantContextUser>();
		UserSettings->Prompt = FString(TEXT("Bish bosh"));

		FString Context = UAIAssistantToolset::GetProjectContext();
		TestEqual(TEXT("Context"), Context, FString(TEXT("Foo bar\nBish bosh")));
	});
}


#endif  // WITH_DEV_AUTOMATION_TESTS
