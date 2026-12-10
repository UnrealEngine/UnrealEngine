// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/World.h"
#include "LevelInstance/LevelInstanceSettings.h"
#include "LevelInstance/LevelInstanceSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelInstanceSubsystemScriptRefusalsTest, "System.Engine.LevelInstance.Subsystem.ScriptRefusalsReturnFalse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLevelInstanceSubsystemScriptRefusalsTest::RunTest(const FString& Parameters)
{
	ULevelInstanceSubsystem* LevelInstanceSubsystem = UWorld::GetSubsystem<ULevelInstanceSubsystem>(GEditor->GetEditorWorldContext().World());
	if (!TestNotNull(TEXT("Level instance subsystem of the editor world"), LevelInstanceSubsystem))
	{
		return false;
	}

	if (ULevelInstanceSettings::Get()->IsLevelInstanceDisabled())
	{
		AddInfo(TEXT("Level instances are disabled, which refuses every call with another reason."));
		return true;
	}

	// Each refusal is also reported to the calling script, which is the only thing a Python caller sees
	AddExpectedError(TEXT("isn't a level instance"), EAutomationExpectedErrorFlags::Contains, 8);
	TestFalse(TEXT("EditLevelInstance succeeded"), LevelInstanceSubsystem->K2_EditLevelInstance(nullptr));
	TestFalse(TEXT("CommitLevelInstance succeeded"), LevelInstanceSubsystem->K2_CommitLevelInstance(nullptr));
	TestFalse(TEXT("DiscardLevelInstance succeeded"), LevelInstanceSubsystem->DiscardLevelInstance(nullptr));
	TestFalse(TEXT("EditLevelInstancePropertyOverrides succeeded"), LevelInstanceSubsystem->K2_EditLevelInstancePropertyOverrides(nullptr));
	TestFalse(TEXT("CommitLevelInstancePropertyOverrides succeeded"), LevelInstanceSubsystem->K2_CommitLevelInstancePropertyOverrides(nullptr));
	TestFalse(TEXT("DiscardLevelInstancePropertyOverrides succeeded"), LevelInstanceSubsystem->DiscardLevelInstancePropertyOverrides(nullptr));
	TestTrue(TEXT("BreakLevelInstance returns no actors"), LevelInstanceSubsystem->K2_BreakLevelInstance(nullptr).IsEmpty());
	TestTrue(TEXT("MoveActorsToLevelInstance returns no actors"), LevelInstanceSubsystem->MoveActorsToLevelInstance(TArray<AActor*>(), nullptr).IsEmpty());

	AddExpectedError(TEXT("valid actor"), EAutomationExpectedErrorFlags::Contains, 1);
	TestNull(TEXT("CreateLevelInstanceFromActors level instance"), LevelInstanceSubsystem->CreateLevelInstanceFromActors({ nullptr }, TEXT("/Game/ScriptRefusalsTest/LI_Null")));
	return true;
}

#endif
