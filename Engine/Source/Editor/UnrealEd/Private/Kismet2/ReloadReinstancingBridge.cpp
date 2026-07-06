// Copyright Epic Games, Inc. All Rights Reserved.

#include "Kismet2/ReloadReinstancingBridge.h"

static IReloadReinstancingBridge* GReloadReinstancingBridge = nullptr;

void SetReloadReinstancingBridge(IReloadReinstancingBridge* InBridge)
{
	GReloadReinstancingBridge = InBridge;
}

IReloadReinstancingBridge* GetReloadReinstancingBridge()
{
	return GReloadReinstancingBridge;
}
