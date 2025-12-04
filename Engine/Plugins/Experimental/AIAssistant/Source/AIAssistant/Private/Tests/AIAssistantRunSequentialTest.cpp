// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"

#include "AIAssistantRunSequential.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

using UE::AIAssistant::RunSequential;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApplicationRunSequentialSuccess,
	"AI.Assistant.RunSequential.Success",
	AIAssistantTest::Flags);

bool FAIAssistantWebApplicationRunSequentialSuccess::RunTest(const FString& UnusedParameters)
{
	// Track the order and values of lambda invocations.
	TArray<int32> TestInputs = { 1, 2, 3, 4, 5 };
	TArray<int32> ProcessedValues;
	auto Result = RunSequential(
		TestInputs,
		[&ProcessedValues](int32 Value) -> TFuture<TValueOrError<void, FString>>
		{
			ProcessedValues.Add(Value);
			return MakeFulfilledPromise<TValueOrError<void, FString>>(MakeValue()).GetFuture();
		});

	TestTrue(
		TEXT("RunSequential should return true for all successful operations"),
		Result.Get().HasValue());
	TestEqual(TEXT("All inputs should be processed"), ProcessedValues.Num(), TestInputs.Num());

	// Validate that lambdas were called in the correct sequential order.
	for (int32 i = 0; i < TestInputs.Num(); ++i)
	{
		TestEqual(
			FString::Printf(TEXT("Input %d should be processed in order"), i),
			ProcessedValues[i],
			TestInputs[i]);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApplicationRunSequentialFailure,
	"AI.Assistant.RunSequential.Failure",
	AIAssistantTest::Flags);
bool FAIAssistantWebApplicationRunSequentialFailure::RunTest(
	const FString& UnusedParameters)
{
	// Predicate that fails on value 3
	TArray<int32> TestInputs = { 1, 2, 3, 4, 5 };
	TArray<int32> ProcessedValues;
	auto Result = RunSequential(
		TestInputs,
		[&ProcessedValues](int32 Value)
		{
			ProcessedValues.Add(Value);
			bool bShouldSucceed = (Value != 3);
			if (bShouldSucceed)
			{
				return MakeFulfilledPromise<TValueOrError<void, FString>>(MakeValue()).GetFuture();
			}
			else
			{
				return MakeFulfilledPromise<TValueOrError<void, FString>>(
					MakeError(FString::Printf(TEXT("Operation failed for value %d"), Value)))
					.GetFuture();
			}
		});

	// Validate failure
	if (TestTrue(
		TEXT("RunSequential should return an error when an operation fails"),
		Result.Get().HasError()))
	{
		TestEqual(
			TEXT("RunSequential should propagate the error message"),
			Result.Get().GetError(), TEXT("Operation failed for value 3"));
	}

	// Validate that processing stopped after the failure
	TestEqual(TEXT("Should process up to and including the failed item"), ProcessedValues.Num(), 3);
	TestEqual(TEXT("First value should be 1"), ProcessedValues[0], 1);
	TestEqual(TEXT("Second value should be 2"), ProcessedValues[1], 2);
	TestEqual(TEXT("Third value should be 3 (the failing value)"), ProcessedValues[2], 3);

	return true;
}

#endif