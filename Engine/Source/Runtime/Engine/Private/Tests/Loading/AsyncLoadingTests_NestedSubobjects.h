// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ObjectMacros.h"
#include "AsyncLoadingTests_NestedSubobjects.generated.h"

/** An object that owns an instanced subobject of its own class, so that instanced subobjects can be nested to any depth. */
UCLASS()
class UAsyncLoadingTests_NestedSubobjects : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(Instanced)
	TObjectPtr<UAsyncLoadingTests_NestedSubobjects> Child;

	UPROPERTY()
	int32 Value = 0;
};
