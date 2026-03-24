// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ColorConverterTest.generated.h"


UCLASS(BlueprintType)
class UColorConverterTestObject : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, Category="ColorConverterTest")
	void TestDefault(
		FColor TestColor = FColor(10, 20, 30, 40),
		FLinearColor TestLinearColor = FLinearColor(0.1, 0.2, 0.3, 0.4)) {}
};

USTRUCT(BlueprintType)
struct FColorConverterTest
{
	GENERATED_BODY()
public:
	UPROPERTY()
	FColor TestColor = FColor::White;

	UPROPERTY()
	FLinearColor TestLinearColor = FLinearColor::White;
};
