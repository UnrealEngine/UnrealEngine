// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncFunctionResult/AsyncFunctionResultBool.h"
#include "Tests/AsyncFunctionResultTest.h"

#if WITH_DEV_AUTOMATION_TESTS

UE_ASYNC_FUNCTION_RESULT_WITH_VALUE_SPEC(
	Bool, UAsyncFunctionResultBool, bool,
	[]() -> bool { return true; },
	[](const bool& ExpectedValue) -> TSharedPtr<FJsonValue> {
		return MakeShared<FJsonValueBoolean>(ExpectedValue);
	})

#endif  // WITH_DEV_AUTOMATION_TESTS
