// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/AssertionMacros.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"

#include "AIAssistantWebApi.h"
#include "Tests/AIAssistantWebJavaScriptResultDelegateAccessor.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	class FFakeWebApi : public FWebApi
	{
	public:
		// Function executed by the FWebJavaScriptFunctionExecutor used to construct FFakeWebApi.
		struct FExecutedAsyncFunction
		{
			// Name of the executed function.
			FString FunctionName;
			// Arguments passed to the function.
			FString Arguments;
			// Handler for the result of the function.
			FString HandlerId;
		};

	public:
		using FWebApi::FWebApi;
		virtual ~FFakeWebApi() = default;

		// Ensure a JavaScript function was called with the specified arguments.
		TUniquePtr<FExecutedAsyncFunction> TestExpectAsyncFunctionCall(
			FAutomationTestBase& TestCase,
			const TCHAR* FunctionName,
			const TCHAR* Arguments = TEXT("")) const;

		// Ensure a JavaScript function was called with the specified arguments and complete it
		// with ResultJson as a result of error if bResultJsonIsError is true.
		bool TestExpectAsyncFunctionCallAndComplete(
			FAutomationTestBase& TestCase,
			const TCHAR* FunctionName,
			const TCHAR* Arguments,
			const TCHAR* ResultJson,
			bool bResultJsonIsError);

		// Ensure a JavaScript function was called with the specified arguments and complete it
		// with ResultJson as a result of error if bResultJsonIsError is true. Also, validate the
		// future receives the appropriate TValueOrError from ResultJson and bResultJsonIsError.
		template<typename ResultFutureType>
		bool TestExpectAsyncFunctionCallAndComplete(
			FAutomationTestBase& TestCase,
			const TCHAR* FunctionName,
			const TCHAR* Arguments,
			ResultFutureType& ResultFuture,
			const TCHAR* ResultJson,
			bool bResultJsonIsError)
		{
			if (!(TestCase.TestFalse(
					FString::Printf(TEXT("%s_CompleteBeforeHandler"), FunctionName),
					ResultFuture.IsReady()) &&
				TestExpectAsyncFunctionCallAndComplete(
					TestCase, FunctionName, Arguments, ResultJson, bResultJsonIsError) &&
				TestCase.TestTrue(
					FString::Printf(TEXT("%s_CompleteAfterHandler"), FunctionName),
					ResultFuture.IsReady())))
			{
				return false;
			}
			const auto& Result = ResultFuture.Get();
			bool bCompletedAsExpected;
			bCompletedAsExpected = TestCase.TestEqual(
				FString::Printf(TEXT("%s_ResultHasError"), FunctionName),
				Result.HasError(), bResultJsonIsError);
			bCompletedAsExpected = TestCase.TestEqual(
				FString::Printf(TEXT("%s_HasExpectedResult"), FunctionName),
				bResultJsonIsError ? Result.GetError() : GetValueOrEmptyString(Result),
				ResultJson) && bCompletedAsExpected;
			return bCompletedAsExpected;
		}

		// Find executed functions by name.
		TArray<FExecutedAsyncFunction> FindExecutedAsyncFunctions(
			const FString& FunctionName) const;

		// Remove executed functions by name.
		void RemoveAsyncFunctions(const FString& FunctionName);

		// Complete an executed function.
		void CompleteAsyncFunction(
			const FExecutedAsyncFunction& ExecutedAsyncFunction,
			const FString& ResultJson, bool bResultJsonIsError);

	protected:
		void ExecuteAsyncFunction(
			const TCHAR* FunctionName, const TCHAR* Arguments, const TCHAR* HandlerId) override;

		// If possible, get the value of a result as JSON.  If the value cannot be converted to
		// JSON return an empty string.
		template<typename ValueType>
		FString GetValueOrEmptyString(const TValueOrError<ValueType, FString>& ValueOrError)
		{
			check(!ValueOrError.HasError());
			return ValueOrError.GetValue().ToJson(false);
		}

		// Return an empty string for the value of a void TValueOrError.
		template<>
		FString GetValueOrEmptyString<void>(const TValueOrError<void, FString>& ValueOrError)
		{
			check(!ValueOrError.HasError());
			return FString();
		}

	public:
		TArray<FExecutedAsyncFunction> ExecutedAsyncFunctions;
	};
}

#endif