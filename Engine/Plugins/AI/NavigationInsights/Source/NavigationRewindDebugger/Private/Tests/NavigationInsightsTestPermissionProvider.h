// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "UObject/Object.h"

#include "NavigationInsightsTestPermissionProvider.generated.h"

/** A permission provider whose restricted mode a test sets, to check what the Navigation Insights toolset hides. */
UCLASS(Hidden, Transient, HideDropdown, NotBlueprintType, NotBlueprintable)
class UNavigationInsightsTestPermissionProvider : public UObject, public IToolsetPermissionProvider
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
