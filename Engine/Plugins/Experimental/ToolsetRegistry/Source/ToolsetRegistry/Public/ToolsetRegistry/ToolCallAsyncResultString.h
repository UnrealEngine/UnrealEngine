// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolCallAsyncResult.h"	

#include "ToolCallAsyncResultString.generated.h"

// Async tool call result that completes with a string.
UCLASS(BlueprintType)
class UToolCallAsyncResultString : public UToolCallAsyncResult
{
	GENERATED_BODY()

public:
	// Set the result.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	bool SetValue(const FString& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FString(InValue), Value);
	}

	// Value of the result if it has been completed. This should only be set via SetValue().
	UPROPERTY(BlueprintReadOnly, Category = "ToolsetRegistry")
	FString Value;
};

