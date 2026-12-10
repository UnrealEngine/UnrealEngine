// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LevelEditorBridge.h"

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"

static ILevelEditorBridge* GLevelEditorBridge = nullptr;

void SetLevelEditorBridge(ILevelEditorBridge* InBridge)
{
	GLevelEditorBridge = InBridge;
}

ILevelEditorBridge* GetLevelEditorBridge()
{
	if (!GLevelEditorBridge && !IsEngineExitRequested())
	{
		// Registration happens synchronously in the LevelEditor module's StartupModule
		FModuleManager::Get().LoadModule(TEXT("LevelEditor"));
	}
	return GLevelEditorBridge;
}
