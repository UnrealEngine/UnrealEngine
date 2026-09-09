// Copyright Epic Games, Inc. All Rights Reserved.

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
