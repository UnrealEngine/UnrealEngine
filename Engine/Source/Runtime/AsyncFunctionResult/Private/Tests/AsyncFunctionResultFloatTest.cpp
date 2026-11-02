// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncFunctionResult/AsyncFunctionResultFloat.h"
#include "Tests/AsyncFunctionResultTest.h"

#if WITH_DEV_AUTOMATION_TESTS

UE_ASYNC_FUNCTION_RESULT_WITH_VALUE_SPEC(
	Float, UAsyncFunctionResultFloat, double,
	[]() -> double { return 3.14; },
	[](const double& ExpectedValue) -> TSharedPtr<FJsonValue> {
		return MakeShared<FJsonValueNumber>(ExpectedValue);
	})

#endif  // WITH_DEV_AUTOMATION_TESTS
