// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameplayDebuggerConfig.h"
#include "GameplayDebuggerLocalController.h"
#include "GameplayDebuggerPlayerManager.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/UObjectHash.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU && WITH_AUTOMATION_TESTS

TEST_CLASS(FGameplayDebuggerEditorWorldCQTest, "System.AI.GameplayDebugger.EditorWorld")
{
	TOptional<bool> SavedEnableInEditor;

	AFTER_EACH()
	{
		if (SavedEnableInEditor.IsSet())
		{
			GetMutableDefault<UGameplayDebuggerUserSettings>()->bEnableGameplayDebuggerInEditor = SavedEnableInEditor.GetValue();
			// the player manager reads the setting once per map, so a fresh map takes this test's editor debugger away again
			if (!SavedEnableInEditor.GetValue())
			{
				FAutomationEditorCommonUtils::CreateNewMap();
			}
			SavedEnableInEditor.Reset();
		}
	}

	TEST_METHOD(EditorWorld_HasOneLocalController)
	{
		ASSERT_THAT(IsNotNull(GEditor));
		// UGameplayDebuggerLocalController is not exported, so its class is found by path
		const UClass* ControllerClass = FindObject<UClass>(nullptr, TEXT("/Script/GameplayDebugger.GameplayDebuggerLocalController"));
		ASSERT_THAT(IsNotNull(ControllerClass));

		// the editor world's player manager reads the setting once, as the map loads
		UGameplayDebuggerUserSettings* Settings = GetMutableDefault<UGameplayDebuggerUserSettings>();
		SavedEnableInEditor = Settings->bEnableGameplayDebuggerInEditor != 0;
		Settings->bEnableGameplayDebuggerInEditor = true;
		UWorld* EditorWorld = FAutomationEditorCommonUtils::CreateNewMap();
		ASSERT_THAT(IsNotNull(EditorWorld));

		AGameplayDebuggerPlayerManager& Manager = AGameplayDebuggerPlayerManager::GetCurrent(EditorWorld);
		UObject* EditorController = Manager.GetEditorController();
		ASSERT_THAT(IsNotNull(EditorController));

		TArray<UObject*> Controllers;
		ForEachObjectWithOuter(&Manager, [ControllerClass, &Controllers](UObject* Object)
		{
			if (Object->IsA(ControllerClass))
			{
				Controllers.Add(Object);
			}
		}, EGetObjectsFlags::None);
		ASSERT_THAT(IsTrue(Controllers.Num() == 1));
		ASSERT_THAT(IsTrue(Controllers[0] == EditorController));
	}
};

#endif // WITH_GAMEPLAY_DEBUGGER_MENU && WITH_AUTOMATION_TESTS
