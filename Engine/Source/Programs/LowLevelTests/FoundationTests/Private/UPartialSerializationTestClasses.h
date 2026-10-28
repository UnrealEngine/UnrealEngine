// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/UObjectPartials.h"
#include "UPartialSerializationTestClasses.generated.h"

UCLASS(Partial)
class UPartialSerializationOwnerObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	int32 OwnerValue = 1;
};
