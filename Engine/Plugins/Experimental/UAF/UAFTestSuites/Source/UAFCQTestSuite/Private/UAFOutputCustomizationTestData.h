// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BindableValue/UAFBindableOutputTypes.h"
#include "UObject/Object.h"
#include "Variables/UAFVariableScope.h"
#include "UAFOutputCustomizationTestData.generated.h"

UCLASS()
class UUAFOutputCustomizationTestObject : public UObject
{
	GENERATED_BODY()

public:
	UUAFOutputCustomizationTestObject()
	{
		FixedEnum.EnumClass = StaticEnum<EUAFVariableScope>();
	}

	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableOutputFloat Output;

	UPROPERTY(EditAnywhere, Category = "Test", meta = (BindableStructType = "/Script/CoreUObject.Vector"))
	FBindableOutputStruct TaggedStruct;

	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableOutputEnum FixedEnum;

	UPROPERTY(EditAnywhere, Category = "Test")
	TArray<FBindableOutputEnum> Enums;
};
