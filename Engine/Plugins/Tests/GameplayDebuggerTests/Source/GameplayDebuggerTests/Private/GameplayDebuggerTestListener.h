// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "UObject/Object.h"
#include "GameplayDebuggerTestListener.generated.h"

/** Runs a native callback from a result's OnCompleted, which binds UFUNCTIONs only. */
UCLASS()
class UGameplayDebuggerTestListener : public UObject
{
	GENERATED_BODY()

public:
	TFunction<void(UAsyncFunctionResult&)> Callback;

	UFUNCTION()
	void OnCompleted(UAsyncFunctionResult* Result)
	{
		if (Callback && Result)
		{
			Callback(*Result);
		}
	}
};
