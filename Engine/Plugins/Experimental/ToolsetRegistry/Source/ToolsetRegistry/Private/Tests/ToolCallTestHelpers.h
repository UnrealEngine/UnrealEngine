// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"
#include "ToolsetRegistry/ToolCallScriptExceptionHandler.h"

namespace UE::ToolsetRegistry::TestHelpers
{
	// Helper to execute a tool call for parameter validation.  Instantiates a tool call script exception
	// handler to capture errors raised during parameter validation before invoking the function.
	inline FJsonValueOrError ExecuteToolCallWithJson(
		UObject* TestObject,
		const FString& FunctionName,
		const FString& InputJson)
	{
		check(TestObject);
		UFunction* Function = TestObject->GetClass()->FindFunctionByName(*FunctionName);
		if (!Function)
		{
			return MakeError(FString(TEXT("Function not found")));
		}

		auto ToolCall = MakeShared<FObjectFunctionToolCall>(TestObject, Function);
		TSharedPtr<Internal::FToolCallScriptExceptionHandler> ExceptionHandler =
			MakeShared<Internal::FToolCallScriptExceptionHandler>();

		TFuture<FJsonValueOrError> ResultFuture = ToolCall->Execute(
			FObjectFunctionToolCall::FFunctionInputParamsJson(
				TInPlaceType<FString>(), InputJson),
			ExceptionHandler);

		return ResultFuture.Get();
	}
}
