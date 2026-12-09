// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "EditorSysConfigAssistantSettings.generated.h"

UCLASS(MinimalAPI, config = Editor, defaultconfig)
class UEditorSysConfigAssistantSettings : public UObject
{
public:
	GENERATED_BODY()

	/** Whether a cooked editor is allowed to create UEditorSysConfigAssistantSubsystem. */
	UPROPERTY(config)
	bool bAllowedInCookedEditor = false;
};
