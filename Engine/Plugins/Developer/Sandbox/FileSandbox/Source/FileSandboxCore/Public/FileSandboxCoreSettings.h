// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/UObjectGlobals.h"

#include "FileSandboxCoreSettings.generated.h"

#define UE_API SANDBOXEDEDITING_API

UCLASS(MinimalAPI, config=Engine)
class UFileSandboxCoreSettings : public UObject
{
	GENERATED_BODY()
public:
	/**
	 * Should we always ask the user to persist sandbox contents when leaving a sandbox?
	 */
	UPROPERTY(config, EditAnywhere, Category = "Actions", meta = (DisplayName="Ask to persist when leaving the sandbox"))
	bool bAskToPersistWhenLeavingSandbox = true;
};

#undef UE_API

