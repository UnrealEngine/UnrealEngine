// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/Transactor.h"
#endif

#include "ToolsetRegistry/ToolCallAsyncResultString.h"

#include "ObjectFunctionToolCallTest.generated.h"

class UTransactor;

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

	// What GEditor->Trans was while the tool below ran, so a test can see whether the dispatch
	// bracketed the invocation with the call's capture buffer installed.
	static inline TWeakObjectPtr<UTransactor> BufferSeenDuringInvoke;

	UFUNCTION(BlueprintCallable, Category="Main")
	static float TestFuncRecordingTheEditorsBuffer()
	{
#if WITH_EDITOR
		BufferSeenDuringInvoke = GEditor ? GEditor->Trans.Get() : nullptr;
#endif
		return 0.0f;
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
