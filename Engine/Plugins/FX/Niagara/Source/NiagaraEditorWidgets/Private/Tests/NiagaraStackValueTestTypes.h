// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "NiagaraStackValueTestTypes.generated.h"

UCLASS()
class UNiagaraStackValueReferenceTestObject : public UObject
{
	GENERATED_BODY()
};

USTRUCT()
struct FNiagaraStackValueReferenceTestData
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> Object;
};
