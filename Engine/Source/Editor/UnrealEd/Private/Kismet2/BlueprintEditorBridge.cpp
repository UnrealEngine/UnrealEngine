// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
