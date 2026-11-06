// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncFunctionResult/AsyncFunctionResultStringArray.h"
#include "Tests/AsyncFunctionResultTest.h"

#if WITH_DEV_AUTOMATION_TESTS

UE_ASYNC_FUNCTION_RESULT_WITH_VALUE_SPEC(
	StringArray, UAsyncFunctionResultStringArray, TArray<FString>,
	[]() -> TArray<FString> { return TArray<FString>({ TEXT("First"), TEXT("Second") }); },
	[](const TArray<FString>& ExpectedValue) -> TSharedPtr<FJsonValue> {
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FString& String : ExpectedValue)
		{
			Values.Add(MakeShared<FJsonValueString>(String));
		}
		return MakeShared<FJsonValueArray>(Values);
	})

#endif  // WITH_DEV_AUTOMATION_TESTS
