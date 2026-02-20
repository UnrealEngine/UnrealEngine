// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectFunctionToolCallTest.h"

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "Tests/ToolsetRegistryTestFlags.h"
#include "Tests/UntilFutureCommand.h"
#include "ToolsetRegistryModule.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

#define DEBUG_PRINT_JSONS_TO_LOG 0

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ToolsetRegistry
{
	namespace
	{
		void PrintJsonToLog(
			const TCHAR* Name, const TSharedPtr<FJsonObject>& JsonObject)
		{
			if (JsonObject)
			{
				FString JsonString =
					UE::ToolsetRegistry::Internal::JsonToString(JsonObject.ToSharedRef());
				UE_LOG(LogToolsetRegistry, Display, TEXT("Json \"%s\" is valid -\n%s"), Name, *JsonString);
			}
			else
			{
				UE_LOG(LogToolsetRegistry, Error, TEXT("Json \"%s\" is invalid."), Name);
			}
		}
		
		// Ensure a tool call result has no error.
		bool TestHasNoError(FAutomationTestBase& Test, FObjectFunctionToolCall::FToolCallResult& Result)
		{
			const FString* Error = Result.TryGetError();
			return !Error || Test.TestEqual(TEXT("Tool call result has no error."), *Error, TEXT(""));
		}

		// Ensure a tool call result has a valid value.
		TSharedPtr<FJsonObject> TestHasValue(
			FAutomationTestBase& Test, FObjectFunctionToolCall::FToolCallResult& Result)
		{
			TSharedPtr<FJsonObject> JsonObject;
			if (TestHasNoError(Test, Result) &&
				Test.TestTrue(TEXT("Tool call result has value."), Result.HasValue()))
			{
				JsonObject = Result.GetValue();
				Test.TestTrue(TEXT("Tool call result has valid value."), JsonObject.IsValid());
#if DEBUG_PRINT_JSONS_TO_LOG
				if (JsonObject)
				{
					PrintJsonToLog(TEXT("Tool call result value"), JsonObject.ToSharedRef());
				}
#endif  // DEBUG_PRINT_JSONS_TO_LOG
			}
			return JsonObject;
		}

		// Ensure a tool call result JSON object has a returnValue field.
		TSharedPtr<FJsonObject> TestHasReturnValueField(
			FAutomationTestBase& Test, FObjectFunctionToolCall::FToolCallResult& Result,
			EJson JsonType)	
		{
			TSharedPtr<FJsonObject> JsonObject = TestHasValue(Test, Result);
			if (JsonObject &&
				!Test.TestTrue(
					TEXT("Tool call result has returnValue."),
					JsonObject->HasTypedField(TEXT("returnValue"), JsonType)))
			{
				JsonObject.Reset();
			}
			return JsonObject;
		}
	}

	// Test function with required param.

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FObjectFunctionToolCallTestExecuteToolCallFunctionWithRequiredParam,
		"AI.ToolsetRegistry.ObjectFunctionToolCall.ExecuteToolCallFunctionWithRequiredParam",
		ToolsetRegistryTest::Flags);

	bool FObjectFunctionToolCallTestExecuteToolCallFunctionWithRequiredParam::RunTest(
		const FString& Parameters)
	{
		static const FName FunctionName = "TestFuncWithRequiredParam";
		static constexpr float ClassFloatValue = 20.0f;
		static constexpr float FunctionInputFloatValue = 3.0f;
		static const FString FunctionInputParamsJsonString =
			FString::Printf(TEXT("{\n\"InFloat\": %f\n}"), FunctionInputFloatValue);

		// Create an object and provide it specific internal state. 
		// (For this test - Using TStrongObjectPtr to prevent GC.)

		const TStrongObjectPtr InstanceObject =
			TStrongObjectPtr(NewObject<UToolCallFakeClass>());

		InstanceObject->Float = ClassFloatValue;

		// Execute.

		const FObjectFunctionToolCall ToolCall =
			FObjectFunctionToolCall::ConstructWithNamedClassFunction(
				InstanceObject.Get(), FunctionName);

		FObjectFunctionToolCall::FFunctionInputParamsJson FunctionInputParamsJson;
		FunctionInputParamsJson.Set<FString>(FunctionInputParamsJsonString);

		AddCommand(
			UE::ToolsetRegistry::Internal::FUntilFutureCommand<
					FObjectFunctionToolCall::FToolCallResult>::Create(
				ToolCall.Execute(FunctionInputParamsJson),
				[this, InstanceObject](
					FObjectFunctionToolCall::FToolCallResult&& ToolCallResult) -> void
				{
					TSharedPtr<FJsonObject> JsonObject =
						TestHasReturnValueField(*this, ToolCallResult, EJson::Number);
					if (!JsonObject) return;
					TestNearlyEqual(
						TEXT("Tool call result value's returnValue"),
						static_cast<float>(JsonObject->GetNumberField(TEXT("returnValue"))),
						InstanceObject->TestFuncWithRequiredParam(FunctionInputFloatValue),
						0.0001f);
				}));

		return true;
	}

	// Test function with optional param.

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FObjectFunctionToolCallTestExecuteToolCallFunctionWithOptionalParam,
		"AI.ToolsetRegistry.ObjectFunctionToolCall.ExecuteToolCallFunctionOptionalParam",
		ToolsetRegistryTest::Flags);

	bool FObjectFunctionToolCallTestExecuteToolCallFunctionWithOptionalParam::RunTest(
		const FString& Parameters)
	{
		static const FName FunctionName = "TestFuncWithOptionalParam";
		static constexpr float ClassFloatValue = 20.0f;

		// Create an object and provide it specific internal state. 
		// (For this test - Using TStrongObjectPtr to prevent GC.)

		const TStrongObjectPtr InstanceObject =
			TStrongObjectPtr(NewObject<UToolCallFakeClass>());

		InstanceObject->Float = ClassFloatValue;

		// Execute.

		const TOptional<FObjectFunctionToolCall> ToolCall =
			FObjectFunctionToolCall::ConstructWithNamedClassFunction(InstanceObject.Get(), FunctionName);
		if (!TestTrue(TEXT("Tool call created from class and function name."),
			ToolCall.IsSet()))
		{
			return false;
		}

		AddCommand(
			UE::ToolsetRegistry::Internal::FUntilFutureCommand<
					FObjectFunctionToolCall::FToolCallResult>::Create(
				ToolCall->Execute(),
				[this, InstanceObject](
					FObjectFunctionToolCall::FToolCallResult&& ToolCallResult) -> void
				{
					TSharedPtr<FJsonObject> JsonObject =
						TestHasReturnValueField(*this, ToolCallResult, EJson::Number);
					if (!JsonObject) return;

					TestNearlyEqual(
						TEXT("Tool call result value's returnValue"),
						static_cast<float>(JsonObject->GetNumberField(TEXT("returnValue"))),
						InstanceObject->TestFuncWithOptionalParam(),
						0.0001f);
				}));
		return true;
	}

}

#endif

PRAGMA_ENABLE_DEPRECATION_WARNINGS


