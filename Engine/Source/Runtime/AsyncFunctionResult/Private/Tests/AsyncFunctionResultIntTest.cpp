// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncFunctionResult/AsyncFunctionResultInt.h"
#include "Tests/AsyncFunctionResultTest.h"

#if WITH_DEV_AUTOMATION_TESTS

UE_ASYNC_FUNCTION_RESULT_WITH_VALUE_SPEC(
	Int, UAsyncFunctionResultInt, int32,
	[]() -> int32 { return 42; },
	[](const int32& ExpectedValue) -> TSharedPtr<FJsonValue> {
		return MakeShared<FJsonValueNumber>(ExpectedValue);
	})

#endif  // WITH_DEV_AUTOMATION_TESTS
