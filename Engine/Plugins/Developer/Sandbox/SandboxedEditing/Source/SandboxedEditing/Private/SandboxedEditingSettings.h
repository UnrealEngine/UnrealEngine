// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/UObjectGlobals.h"
#include "SandboxedEditingSettings.generated.h"

UCLASS(MinimalAPI, config=Engine)
class USandboxedEditingSettings : public UObject
{
	GENERATED_BODY()
public:
	
	static USandboxedEditingSettings* Get() { return GetMutableDefault<USandboxedEditingSettings>(); }
	
	/** Should we always ask the user to persist sandbox contents when leaving a sandbox? */
	UPROPERTY(config, EditAnywhere, Category = "Actions", meta = (DisplayName="Ask to persist when leaving the sandbox"))
	bool bAskToPersistWhenLeavingSandbox = true;
};


