// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Object.h"

#include "RigMapperTestInstancedStructHolder.generated.h"

/**
 * Test-only holder of instanced structs. It stands in for assets such as an IK Retargeter, whose op stack keeps
 * its object references inside instanced structs, without making RigMapperEditor depend on those plugins.
 */
UCLASS(Transient, NotBlueprintable, HideDropdown)
class URigMapperTestInstancedStructHolder : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<FInstancedStruct> Values;
};
