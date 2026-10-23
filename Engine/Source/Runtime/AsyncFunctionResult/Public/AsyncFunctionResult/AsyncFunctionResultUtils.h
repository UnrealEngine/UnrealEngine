// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Containers/StringView.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "AsyncFunctionResult/AsyncFunctionResult.h"

#define UE_API ASYNCFUNCTIONRESULT_API

namespace UE::AsyncFunctionResult
{
	/// Returns a result that has already failed with Error, for an async function that rejects
	/// its arguments before starting any work.
	template<UE::CDerivedFrom<UAsyncFunctionResult> ResultT>
	[[nodiscard]] ResultT* MakeErrorResult(const FString& Error)
	{
		ResultT* Result = NewObject<ResultT>();
		Result->SetError(Error);
		return Result;
	}

	/// Returns a pending result and runs Function with it on the next core ticker update, for work
	/// that is unsafe on the stack of the call that started it, such as loading or unloading
	/// plugins. Function must complete the result, now or later; the reference it receives keeps
	/// the result alive for as long as it is held.
	///
	/// @note Game thread only.
	template<UE::CDerivedFrom<UAsyncFunctionResult> ResultT>
	[[nodiscard]] ResultT* RunOnNextTick(TFunction<void(const TStrongObjectPtr<ResultT>&)>&& Function)
	{
		ResultT* Result = NewObject<ResultT>();
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[StrongResult = TStrongObjectPtr<ResultT>(Result), Function = MoveTemp(Function)](float) -> bool
			{
				Function(StrongResult);
				return false;
			}));
		return Result;
	}

	/// Returns the error of an operation that failed: "<FunctionName>: <FailReason>", or
	/// "<FunctionName>: the operation failed; see the log for details." when FailReason is empty.
	UE_API FString FormatFailure(const TCHAR* FunctionName, FStringView FailReason = {});

	/// Returns the error of an operation that was canceled: "<FunctionName>: the operation was canceled."
	UE_API FString FormatCanceled(const TCHAR* FunctionName);
}

#undef UE_API
