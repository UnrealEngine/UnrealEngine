// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Engine/Engine.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"

#if WITH_DEV_AUTOMATION_TESTS

// A smoke test that needs no content: the engine is up and this project's module is loaded. Run it headless with
// Scripts/RunTests.ps1 (or: UnrealEditor-Cmd <uproject> -AgentMode -ExecCmds="Automation RunTests Project.Smoke; Quit").
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTP_AgentReadySmokeTest, "Project.Smoke.EngineUp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FTP_AgentReadySmokeTest::RunTest(const FString& Parameters)
{
	TestNotNull(TEXT("GEngine"), GEngine);
	TestTrue(TEXT("project name is set"), FApp::HasProjectName());
	TestTrue(TEXT("this module is loaded"), FModuleManager::Get().IsModuleLoaded(TEXT("TP_AgentReady")));
	return true;
}

#endif
