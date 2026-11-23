// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"

#include "ShellToolsetTestPermissionProvider.generated.h"

UCLASS(Hidden)
class UShellToolsetTestPermissionProvider : public UObject, public IToolsetPermissionProvider
{
	GENERATED_BODY()

public:
	bool bRestricted = false;

	virtual TArray<FString> GetGrantedRoles() const override { return {}; }
	virtual bool IsRestricted() const override { return bRestricted; }
};
