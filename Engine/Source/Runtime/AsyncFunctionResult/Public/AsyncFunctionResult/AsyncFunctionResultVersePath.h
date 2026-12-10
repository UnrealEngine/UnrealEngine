// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Containers/VersePath.h"

#include "AsyncFunctionResultVersePath.generated.h"

#define UE_API ASYNCFUNCTIONRESULT_API

// Async function result that completes with a Verse path. Verse paths are exposed to Python, not to Blueprints.
UCLASS(MinimalAPI, meta = (PythonType))
class UAsyncFunctionResultVersePath : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	// Set the result.
	UFUNCTION(meta = (PythonCallable), Category = "AsyncFunctionResult")
	bool SetValue(const UE::Core::FVersePath& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(UE::Core::FVersePath(InValue), Value);
	}

	// Value of the result.
	UPROPERTY(meta = (PythonReadOnly))
	UE::Core::FVersePath Value;
};

#undef UE_API
