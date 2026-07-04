// Copyright Epic Games, Inc. All Rights Reserved.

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
