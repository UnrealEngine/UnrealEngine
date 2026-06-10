// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolCallAsyncResult.h"

#include "ToolCallAsyncResultBool.generated.h"

#define UE_API TOOLSETREGISTRY_API

// Async tool call result that completes with a boolean.
UCLASS(BlueprintType)
class UToolCallAsyncResultBool : public UToolCallAsyncResult
{
	GENERATED_BODY()

public:
	// Set the result.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	bool SetValue(const bool& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(bool(InValue), Value);
	}

	// Value of the result.
	UPROPERTY(BlueprintReadOnly, Category = "ToolsetRegistry")
	bool Value = false;
};

#undef UE_API
