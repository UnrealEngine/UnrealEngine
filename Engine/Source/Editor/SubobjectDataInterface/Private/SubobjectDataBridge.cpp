// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
