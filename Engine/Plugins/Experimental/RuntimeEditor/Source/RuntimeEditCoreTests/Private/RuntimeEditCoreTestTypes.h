// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"

#include "RuntimeEditCoreTestTypes.generated.h"

USTRUCT()
struct FRuntimeEditCoreTestPayload
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/** A payload of a type derived from FRuntimeEditCoreTestPayload, which a handler expecting that type accepts. */
USTRUCT()
struct FRuntimeEditCoreTestDerivedPayload : public FRuntimeEditCoreTestPayload
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Extra = 0;
};
