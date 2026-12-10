// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubobjectEditorBridge.h"

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"

static ISubobjectEditorBridge* GSubobjectEditorBridge = nullptr;

void SetSubobjectEditorBridge(ISubobjectEditorBridge* InBridge)
{
	GSubobjectEditorBridge = InBridge;
}

ISubobjectEditorBridge* GetSubobjectEditorBridge()
{
	if (!GSubobjectEditorBridge && !IsEngineExitRequested())
	{
		FModuleManager::Get().LoadModule(TEXT("SubobjectEditor"));
	}
	return GSubobjectEditorBridge;
}
