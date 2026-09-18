// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolCallAsyncResult.h"

#include "ToolCallAsyncResultInt.generated.h"

#define UE_API TOOLSETREGISTRY_API

// Async tool call result that completes with an integer.
UCLASS(BlueprintType)
class UToolCallAsyncResultInt : public UToolCallAsyncResult
{
	GENERATED_BODY()

public:
	// Set the result.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	bool SetValue(const int32& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(int32(InValue), Value);
	}

	// Value of the result.
	UPROPERTY(BlueprintReadOnly, Category = "ToolsetRegistry")
	int32 Value = 0;
};

#undef UE_API
