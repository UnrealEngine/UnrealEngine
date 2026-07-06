// Copyright Epic Games, Inc. All Rights Reserved.

#include "Kismet2/BlueprintEditorBridge.h"

static IBlueprintEditorBridge* GBlueprintEditorBridge = nullptr;

void SetBlueprintEditorBridge(IBlueprintEditorBridge* InBridge)
{
	GBlueprintEditorBridge = InBridge;
}

IBlueprintEditorBridge* GetBlueprintEditorBridge()
{
	return GBlueprintEditorBridge;
}
