// Copyright Epic Games, Inc. All Rights Reserved.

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
