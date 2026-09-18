// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolCallAsyncResult.h"

#include "ToolCallAsyncResultFloat.generated.h"

#define UE_API TOOLSETREGISTRY_API

// Async tool call result that completes with a double-precision float.
// Python `float` maps to FDoubleProperty by default.
UCLASS(BlueprintType)
class UToolCallAsyncResultFloat : public UToolCallAsyncResult
{
	GENERATED_BODY()

public:
	// Set the result.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	bool SetValue(const double& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(double(InValue), Value);
	}

	// Value of the result.
	UPROPERTY(BlueprintReadOnly, Category = "ToolsetRegistry")
	double Value = 0.0;
};

#undef UE_API
