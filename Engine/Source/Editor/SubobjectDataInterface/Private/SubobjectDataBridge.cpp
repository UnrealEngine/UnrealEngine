// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubobjectDataBridge.h"

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"

static ISubobjectDataBridge* GSubobjectDataBridge = nullptr;

void SetSubobjectDataBridge(ISubobjectDataBridge* InBridge)
{
	GSubobjectDataBridge = InBridge;
}

ISubobjectDataBridge* GetSubobjectDataBridge()
{
	check(GSubobjectDataBridge);
	return GSubobjectDataBridge;
}
