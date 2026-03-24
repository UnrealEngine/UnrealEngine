// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/KismetSystemLibrary.h"

#include "ToolCallScriptExceptionHandlerTest.generated.h"


UCLASS(BlueprintType)
class UToolCallScriptExceptionHandlerTestObject : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, Category="ToolCallScriptExceptionHandlerTest")
	void TestSpecObjectParam(UToolCallScriptExceptionHandlerTestObject* TestObject) {}

	UFUNCTION(BlueprintCallable, Category="ToolCallScriptExceptionHandlerTest")
	void TestMultipleRefs(
		UToolCallScriptExceptionHandlerTestObject* FirstObject,
		UToolCallScriptExceptionHandlerTestObject* SecondObject) {}

	UFUNCTION(BlueprintCallable, Category="ToolCallScriptExceptionHandlerTest")
	void TestEmptyError()
	{
		// Raise an explicitly empty error
		UKismetSystemLibrary::RaiseScriptError(FString());
	}
};
