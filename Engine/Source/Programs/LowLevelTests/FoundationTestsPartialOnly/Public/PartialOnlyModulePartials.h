// Copyright Epic Games, Inc. All Rights Reserved.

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
