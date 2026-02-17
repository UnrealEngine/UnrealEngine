// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistryToolCallTest.h"

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "Tests/ToolsetRegistryTestFlags.h"

#include "ToolsetRegistryToolCall.h"
#include "ToolsetRegistryModule.h"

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
				FString JsonString;
				const TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&JsonString);
				FJsonSerializer::Serialize(JsonObject, JsonWriter);
				UE_LOG(LogToolsetRegistry, Display, TEXT("Json \"%s\" is valid -\n%s"), Name, *JsonString);
			}
			else
			{
				UE_LOG(LogToolsetRegistry, Error, TEXT("Json \"%s\" is invalid."), Name);
			}
		}
	}

	// Test function with required param.

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FToolsetRegistryToolCallTestExecuteToolCallFunctionWithRequiredParam,
		"AI.ToolsetRegistry.ToolCall.ExecuteToolCallFunctionWithRequiredParam",
		ToolsetRegistryTest::Flags);

	bool FToolsetRegistryToolCallTestExecuteToolCallFunctionWithRequiredParam::RunTest(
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
			FObjectFunctionToolCall::ConstructWithNamedClassFunction(InstanceObject.Get(), FunctionName);

		FObjectFunctionToolCall::FFunctionInputParamsJson FunctionInputParamsJson;
		FunctionInputParamsJson.Set<FString>(FunctionInputParamsJsonString);
		const FObjectFunctionToolCall::FToolCallResult ToolCallResult =
			ToolCall.Execute(FunctionInputParamsJson);

		if (!TestTrue("Execute tool call result does not have error.",
			!ToolCallResult.HasError()))
		{
			UE_LOG(LogToolsetRegistry, Error, TEXT("Tool call error - %s"),
				*ToolCallResult.GetError());
			return false;
		}
		if (!TestTrue("Execute tool call result has value.",
			ToolCallResult.HasValue()))
		{
			return false;
		}

		const TSharedPtr<FJsonObject> JsonObject = ToolCallResult.GetValue();

		if (!TestTrue("Execute tool call result has valid value.",
			JsonObject.IsValid()))
		{
			return false;
		}

#if DEBUG_PRINT_JSONS_TO_LOG
		PrintJsonToLog(TEXT("ToolCallWithRequiredParamReturnedJsonObject"),
			JsonObject.ToSharedRef());
#endif

		if (!TestTrue("Return object is not empty (has values.)",
			JsonObject->Values.Num() > 0))
		{
			return false;
		}
		if (!TestTrue(TEXT("Return object has float returnValue."),
			JsonObject->HasTypedField(TEXT("returnValue"), EJson::Number)))
		{
			return false;
		}

		// Check.

		const float ReturnValueFloat =
			JsonObject->GetNumberField(TEXT("returnValue"));
		const float ReturnValueFloatExpected =
			InstanceObject->TestFuncWithRequiredParam(FunctionInputFloatValue);
		const FString TestMessage = FString::Printf(TEXT("Return value %f is expected value %f."),
			ReturnValueFloat, ReturnValueFloatExpected);
		if (!TestTrue(TestMessage,
			ReturnValueFloat == ReturnValueFloatExpected))
		{
			return false;
		}

		// Success.

		return true;
	}

	// Test function with optional param.

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FToolsetRegistryToolCallTestExecuteToolCallFunctionWithOptionalParam,
		"AI.ToolsetRegistry.ToolCall.ExecuteToolCallFunctionOptionalParam",
		ToolsetRegistryTest::Flags);

	bool FToolsetRegistryToolCallTestExecuteToolCallFunctionWithOptionalParam::RunTest(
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
		if (!TestTrue("Tool call created from class and function name.",
			ToolCall.IsSet()))
		{
			return false;
		}

		const FObjectFunctionToolCall::FToolCallResult ToolCallResult = ToolCall->Execute();

		if (!TestTrue("Execute tool call result does not have error.",
			!ToolCallResult.HasError()))
		{
			UE_LOG(LogToolsetRegistry, Error, TEXT("Tool call error - %s"),
				*ToolCallResult.GetError());
			return false;
		}
		if (!TestTrue("Execute tool call result has value.",
			ToolCallResult.HasValue()))
		{
			return false;
		}

		const TSharedPtr<FJsonObject> JsonObject = ToolCallResult.GetValue();

		if (!TestTrue("Execute tool call result has valid value.",
			JsonObject.IsValid()))
		{
			return false;
		}

#if DEBUG_PRINT_JSONS_TO_LOG
		PrintJsonToLog(TEXT("ToolCallWithOptionalParamReturnedJsonObject"),
			JsonObject.ToSharedRef());
#endif

		if (!TestTrue("Return object is not empty (has values.)",
			JsonObject->Values.Num() > 0))
		{
			return false;
		}
		if (!TestTrue(TEXT("Return object has float returnValue."),
			JsonObject->HasTypedField(TEXT("returnValue"), EJson::Number)))
		{
			return false;
		}

		// Check.

		const float ReturnValueFloat =
			JsonObject->GetNumberField(TEXT("returnValue"));
		const float ReturnValueFloatExpected =
			InstanceObject->TestFuncWithOptionalParam();
		const FString TestMessage =
			FString::Printf(TEXT("Return value %f is expected value %f."), ReturnValueFloat, ReturnValueFloatExpected);
		if (!TestTrue(TestMessage,
			ReturnValueFloat == ReturnValueFloatExpected))
		{
			return false;
		}

		// Success.

		return true;
	}

}

#endif

PRAGMA_ENABLE_DEPRECATION_WARNINGS


