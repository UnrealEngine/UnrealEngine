// Copyright Epic Games, Inc. All Rights Reserved.

#include "Kismet2/BlueprintGraphBridge.h"

#include "Misc/AssertionMacros.h"

static IBlueprintGraphBridge* GBlueprintGraphBridge = nullptr;

void SetBlueprintGraphBridge(IBlueprintGraphBridge* InBridge)
{
	GBlueprintGraphBridge = InBridge;
}

IBlueprintGraphBridge& GetBlueprintGraphBridge()
{
	check(GBlueprintGraphBridge);
	return *GBlueprintGraphBridge;
}
