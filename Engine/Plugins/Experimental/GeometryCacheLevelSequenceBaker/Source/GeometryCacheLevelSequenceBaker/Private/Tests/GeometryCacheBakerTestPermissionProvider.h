// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "UObject/Object.h"

#include "GeometryCacheBakerTestPermissionProvider.generated.h"

// Settable test double for IToolsetPermissionProvider. Reflected type names are global, so this module keeps its
// own copy under a distinct name. Not inside WITH_DEV_AUTOMATION_TESTS because UHT does not evaluate that condition.
UCLASS(Hidden, Transient, HideDropdown, NotBlueprintType, NotBlueprintable)
class UGeometryCacheBakerTestPermissionProvider : public UObject, public IToolsetPermissionProvider
{
	GENERATED_BODY()

public:
	bool bRestricted = false;

	//~ Begin IToolsetPermissionProvider
	virtual TArray<FString> GetGrantedRoles() const override
	{
		return {};
	}

	virtual bool IsRestricted() const override
	{
		return bRestricted;
	}
	//~ End IToolsetPermissionProvider
};
