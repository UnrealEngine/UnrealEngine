// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolCallAsyncResultInt.h"
#include "Tests/ToolCallAsyncResultTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

UE_TOOLSET_REGISTRY_TOOL_CALL_ASYNC_RESULT_WITH_VALUE_SPEC(
	Int, UToolCallAsyncResultInt, int32,
	[]() -> int32 { return 42; },
	[](const int32& ExpectedValue) -> TSharedPtr<FJsonValue> {
		return MakeShared<FJsonValueNumber>(ExpectedValue);
	})

#endif  // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
