// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimBlueprintEditorBridge.h"

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"

static IAnimBlueprintEditorBridge* GAnimBlueprintEditorBridge = nullptr;

void SetAnimBlueprintEditorBridge(IAnimBlueprintEditorBridge* InBridge)
{
	GAnimBlueprintEditorBridge = InBridge;
}

IAnimBlueprintEditorBridge* GetAnimBlueprintEditorBridge()
{
	if (!GAnimBlueprintEditorBridge && !IsEngineExitRequested())
	{
		// Registration happens during static init of the AnimGraph module
		FModuleManager::Get().LoadModule(TEXT("AnimGraph"));
	}
	return GAnimBlueprintEditorBridge;
}
