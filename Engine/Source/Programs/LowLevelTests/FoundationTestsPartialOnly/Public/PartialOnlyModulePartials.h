// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CrossModulePartialOwnerClasses.h"
#include "PartialOnlyModulePartials.generated.h"

// The only reflected type in its module, so the module registers nothing but its package and this partial
UPARTIAL(UPartialOnlyModuleOwnerObject)
struct FPartialOnlyModulePartial
{
	GENERATED_BODY()

	UPROPERTY()
	int32 PartialOnlyValue = 31;
};
