// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantFakeWebApi.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	TUniquePtr<FFakeWebApi::FExecutedAsyncFunction> FFakeWebApi::TestExpectAsyncFunctionCall(
		FAutomationTestBase& TestCase,
		const TCHAR* FunctionName,
		const TCHAR* Arguments) const
	{
		TUniquePtr<FExecutedAsyncFunction> ReturnFunction;
		auto FoundFunctions = FindExecutedAsyncFunctions(FunctionName);
		if (TestCase.TestEqual(FunctionName, 1, FoundFunctions.Num()))
		{
			const auto& FoundFunction = FoundFunctions[0];
			bool bCalled;
			bCalled = TestCase.TestEqual(
				FString::Printf(TEXT("%s_Called"), FunctionName),
				FoundFunction.FunctionName, FunctionName);
			bCalled = TestCase.TestEqual(
				FString::Printf(TEXT("%s_Args"), FunctionName),
				FoundFunction.Arguments, Arguments) && bCalled;
			ReturnFunction = MakeUnique<FExecutedAsyncFunction>(FoundFunction);
		}
		return ReturnFunction;
	}

	bool FFakeWebApi::TestExpectAsyncFunctionCallAndComplete(
		FAutomationTestBase& TestCase,
		const TCHAR* FunctionName,
		const TCHAR* Arguments,
		const TCHAR* ResultJson,
		bool bResultJsonIsError)
	{
		auto FoundFunction = TestExpectAsyncFunctionCall(TestCase, FunctionName, Arguments);
		if (!FoundFunction.IsValid()) return false;

		CompleteAsyncFunction(*FoundFunction, ResultJson, bResultJsonIsError);
		return true;
	}

	TArray<FFakeWebApi::FExecutedAsyncFunction> FFakeWebApi::FindExecutedAsyncFunctions(
		const FString& FunctionName) const
	{
		TArray<FExecutedAsyncFunction> FoundFunctions;
		for (const auto& Function : ExecutedAsyncFunctions)
		{
			if (Function.FunctionName == FunctionName) FoundFunctions.Add(Function);
		}
		return FoundFunctions;
	}

	void FFakeWebApi::RemoveAsyncFunctions(const FString& FunctionName)
	{
		ExecutedAsyncFunctions.RemoveAll(
			[&FunctionName](FExecutedAsyncFunction& Function)
			{
				return Function.FunctionName == FunctionName;
			});
	}

	void FFakeWebApi::CompleteAsyncFunction(
		const FExecutedAsyncFunction& ExecutedAsyncFunction,
		const FString& ResultJson, bool bResultJsonIsError)
	{
		FWebJavaScriptResultDelegateAccessor::CallHandleResult(
			*WebJavaScriptResultDelegate, ExecutedAsyncFunction.HandlerId,
			ResultJson, bResultJsonIsError);
	}

	void FFakeWebApi::ExecuteAsyncFunction(
		const TCHAR* FunctionName, const TCHAR* Arguments, const TCHAR* HandlerId)
	{
		FWebApi::ExecuteAsyncFunction(FunctionName, Arguments, HandlerId);
		ExecutedAsyncFunctions.Emplace(
			FExecutedAsyncFunction{ FunctionName, Arguments, HandlerId });
	}
}

#endif