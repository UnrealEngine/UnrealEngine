// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "SequencerToolsTestPermissionProvider.generated.h"

UCLASS(Hidden, Transient, HideDropdown, NotBlueprintType, NotBlueprintable)
class USequencerToolsTestPermissionProvider : public UObject, public IToolsetPermissionProvider
{
	GENERATED_BODY()

public:
	bool bRestricted = false;

	virtual TArray<FString> GetGrantedRoles() const override { return {}; }
	virtual bool IsRestricted() const override { return bRestricted; }
};
