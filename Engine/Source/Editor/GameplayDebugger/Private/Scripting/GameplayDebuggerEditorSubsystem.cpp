// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/GameplayDebuggerEditorSubsystem.h"
#include "ShowFlags/DebugShowFlags.h"
#include "EditorModeManager.h"
#include "GameplayDebuggerEdMode.h"
#include "ILevelEditor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "SLevelViewport.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayDebuggerEditorSubsystem)

bool UGameplayDebuggerEditorSubsystem::IsAIDebugShowFlagEnabled() const
{
	for (const TSharedPtr<SLevelViewport>& Viewport : GetLevelViewports())
	{
		if (Viewport.IsValid() && Viewport->GetAssetViewportClient().EngineShowFlags.As<FDebugShowFlags>().DebugAI)
		{
			return true;
		}
	}
	return false;
}

void UGameplayDebuggerEditorSubsystem::SetAIDebugShowFlagEnabled(const bool bEnabled)
{
	const TArray<TSharedPtr<SLevelViewport>> Viewports = GetLevelViewports();
	if (Viewports.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("There is no level viewport to set the AI Debug show flag on."));
		return;
	}

	for (const TSharedPtr<SLevelViewport>& Viewport : Viewports)
	{
		if (Viewport.IsValid())
		{
			FEditorViewportClient& ViewportClient = Viewport->GetAssetViewportClient();
			ViewportClient.EngineShowFlags.AsMutable<FDebugShowFlags>().SetDebugAI(bEnabled);
			ViewportClient.Invalidate();
		}
	}
}

bool UGameplayDebuggerEditorSubsystem::IsEditorModeActive() const
{
	// the global mode manager asserts in a commandlet and ensures before the level editor exists
	const FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	return !IsRunningCommandlet() && LevelEditorModule && LevelEditorModule->GetFirstLevelEditor().IsValid()
		&& GLevelEditorModeTools().IsModeActive(FGameplayDebuggerEdMode::EM_GameplayDebugger);
}

TArray<TSharedPtr<SLevelViewport>> UGameplayDebuggerEditorSubsystem::GetLevelViewports()
{
	const FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule ? LevelEditorModule->GetFirstLevelEditor() : nullptr;
	return LevelEditor.IsValid() ? LevelEditor->GetViewports() : TArray<TSharedPtr<SLevelViewport>>();
}
