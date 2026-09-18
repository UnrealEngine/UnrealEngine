// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "ToolsetRegistry/ToolsetImage.h"

#include "ToolCallAsyncResultImage.generated.h"

// Async tool call result that completes with a ToolsetImage.
UCLASS(BlueprintType)
class UToolCallAsyncResultImage : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	// Set the result.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	bool SetValue(const FToolsetImage& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FToolsetImage(InValue), Value);
	}

	// Value of the result.
	UPROPERTY(BlueprintReadOnly, Category = "ToolsetRegistry")
	FToolsetImage Value;
};

