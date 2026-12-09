// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ToolsetRegistryEditor/MarkdownSkillScanController.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::AgentMarkdownSkills::Private
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarkdownSkillLifetimeTest, "AIAssistant.AgentMarkdownSkills.WorkerLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMarkdownSkillLifetimeTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), FGuid::NewGuid().ToString());
	const FString Bundle = FPaths::Combine(Root, TEXT("skills/latest"));
	IFileManager::Get().MakeDirectory(*Bundle, true);
	TestTrue(TEXT("Fixture written"), FFileHelper::SaveStringToFile(TEXT("---\nname: latest\ndescription: Current\n---\nComplete body"),
		*FPaths::Combine(Bundle, TEXT("SKILL.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	FScanController Controller;
	ON_SCOPE_EXIT
	{
		Controller.Shutdown();
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	};
	// The first task stays owned until it is polled, so both later requests are superseded whether or not it has finished.
	Controller.Request({ { TEXT("Old"), Root } });
	Controller.Request({ { TEXT("Intermediate"), Root } });
	Controller.Request({ { TEXT("Latest"), Root } });
	Controller.CompleteCurrentTask();
	AgentCapability::FPluginSkillScanResult Result;
	TestFalse(TEXT("Superseded worker cannot publish"), Controller.Poll(Result));
	Controller.CompleteCurrentTask();
	TestTrue(TEXT("Newest request publishes"), Controller.Poll(Result));
	TestEqual(TEXT("One latest record"), Result.Capabilities.Num(), 1);
	if (!Result.Capabilities.IsEmpty())
	{
		TestEqual(TEXT("Intermediate request did not publish"), Result.Capabilities[0].Id, FString(TEXT("skill://Latest/latest")));
	}

	Controller.Request({ { TEXT("Revoked"), Root } });
	Controller.Invalidate();
	Controller.CompleteCurrentTask();
	TestFalse(TEXT("Invalidation without replacement cannot publish"), Controller.Poll(Result));
	Controller.Shutdown();
	Controller.Shutdown();
	Controller.Request({ { TEXT("Stopped"), Root } });
	TestFalse(TEXT("Stopped controller neither restarts nor publishes"), Controller.Poll(Result));
	FScanController Reinitialized;
	Reinitialized.Request({ { TEXT("Fresh"), Root } });
	Reinitialized.CompleteCurrentTask();
	TestTrue(TEXT("New controller can publish after old shutdown"), Reinitialized.Poll(Result));
	return true;
}
}
#endif
