// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
