// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VVMValuePrintingTestObject.generated.h"

UCLASS()
class UVVMValuePrintingTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UVVMValuePrintingTestObject> OtherObject = nullptr;

	// A container for tests that need an element ref.
	UPROPERTY()
	TArray<int32> Numbers;
};
