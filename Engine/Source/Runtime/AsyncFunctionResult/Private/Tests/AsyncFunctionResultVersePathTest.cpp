// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AsyncFunctionResult/AsyncFunctionResultVersePath.h"
#include "Tests/AsyncFunctionResultTest.h"

#if WITH_DEV_AUTOMATION_TESTS

UE_ASYNC_FUNCTION_RESULT_WITH_VALUE_SPEC(
	VersePath, UAsyncFunctionResultVersePath, UE::Core::FVersePath,
	[]() -> UE::Core::FVersePath
	{
		UE::Core::FVersePath VersePath;
		ensure(UE::Core::FVersePath::TryMake(VersePath, TEXTVIEW("/username@domain.com/MyModule")));
		return VersePath;
	},
	[](const UE::Core::FVersePath& ExpectedValue) -> TSharedPtr<FJsonValue> {
		return MakeShared<FJsonValueString>(ExpectedValue.ToString());
	})

#endif  // WITH_DEV_AUTOMATION_TESTS
