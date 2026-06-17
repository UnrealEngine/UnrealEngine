// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolCallAsyncResultBool.h"
#include "Tests/ToolCallAsyncResultTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

UE_TOOLSET_REGISTRY_TOOL_CALL_ASYNC_RESULT_WITH_VALUE_SPEC(
	Bool, UToolCallAsyncResultBool, bool,
	[]() -> bool { return true; },
	[](const bool& ExpectedValue) -> TSharedPtr<FJsonValue> {
		return MakeShared<FJsonValueBoolean>(ExpectedValue);
	})

#endif  // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
