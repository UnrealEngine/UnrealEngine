// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
