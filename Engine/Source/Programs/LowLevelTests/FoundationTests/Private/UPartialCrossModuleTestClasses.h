// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CrossModulePartialOwnerClasses.h"
#include "UPartialCrossModuleTestClasses.generated.h"

// Subclass in another module than its base class, which has partials in both modules
UCLASS(Partial)
class UCrossModuleDerivedPartialOwnerObject : public UCrossModulePartialOwnerObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	int32 DerivedOwnerValue = 100;
};
