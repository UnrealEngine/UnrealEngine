// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolCallAsyncResultString.h"

#include "ObjectFunctionToolCallTest.generated.h"

UCLASS(BlueprintType)
class UToolCallFakeClass : public UObject
{
	GENERATED_BODY()
	
public:
	
	UPROPERTY(EditAnywhere, Category="Main")
	float Float = 0.0f;
	
	UFUNCTION(BlueprintCallable, Category="Main") 
	float TestFuncWithRequiredParam(const float InFloat) const 
	{
		return 100.0f + Float + InFloat; 
	}
	
	UFUNCTION(BlueprintCallable, Category="Main")
	float TestFuncWithOptionalParam(const float InFloat = 3.0f) const
	{
		return 100.0f + Float + InFloat;
	}

	UFUNCTION(BlueprintCallable, Category="Main")
	bool TestFuncWithTOptionalParam(TOptional<FVector> InOpt) const
	{
		return InOpt.IsSet();
	}

	// Returns a result that is never completed here, so a test can inspect what the dispatch path
	// did to it while the "tool" is still notionally running. Weak so the fixture never roots a
	// UObject past a test; the future handler holds the strong reference for the call's duration.
	static inline TWeakObjectPtr<UToolCallAsyncResultString> LastPendingAsyncResult;

	UFUNCTION(BlueprintCallable, Category="Main")
	static UToolCallAsyncResultString* TestFuncReturningPendingAsyncResult()
	{
		UToolCallAsyncResultString* Result = NewObject<UToolCallAsyncResultString>();
		LastPendingAsyncResult = Result;
		return Result;
	}
};
