// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "PCGPropertyAccessorTests.generated.h"

UCLASS(BlueprintInternalUseOnly)
class UPCGPropertyAccessorTestsGetterSetter : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, BlueprintInternalUseOnly, Category="Test")
	void SetValue(double InValue)
	{
		Value = InValue / 2.0;
	}

	UFUNCTION(BlueprintPure, BlueprintInternalUseOnly, Category="Test")
	double GetValue() const
	{
		return Value * 2.0;
	}

	UPROPERTY(BlueprintInternalUseOnly, BlueprintReadWrite, EditAnywhere, Category="Test", Setter=SetValue, Getter=GetValue)
	double Value = 0.0;
};