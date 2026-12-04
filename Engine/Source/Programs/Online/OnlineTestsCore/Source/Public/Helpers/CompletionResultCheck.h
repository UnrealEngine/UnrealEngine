// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "Online/OnlineError.h"
#include "OnlineCatchHelper.h"

// Shared result checks for helper completion callbacks (OnComplete).
// CHECK, not REQUIRE: these run inside the implementation's TFuture continuations, and a failed REQUIRE would throw
// through them and abort the process. The caller hands the returned bool to its promise (or records it for its Tick
// to REQUIRE), which ends the test there instead.
namespace UE::OnlineTests
{

/**
 * No expected error: CHECK the op succeeded. Expected error: CHECK the op returned an error, then CHECK it is the
 * expected one (a success fails the first CHECK). Returns whether the result was as expected.
 */
template <typename ResultType>
bool CheckCompletionResult(const ResultType& Result, const TOptional<ResultType>& ExpectedError)
{
	if (!ExpectedError.IsSet())
	{
		CHECK_OP(Result);
		return Result.IsOk();
	}

	const UE::Online::FOnlineError* ErrorValuePtr = Result.TryGetErrorValue();
	CHECK(ErrorValuePtr != nullptr);
	if (ErrorValuePtr == nullptr)
	{
		return false;
	}
	CHECK(*ErrorValuePtr == ExpectedError->GetErrorValue());
	return *ErrorValuePtr == ExpectedError->GetErrorValue();
}

/**
 * As CheckCompletionResult, but the expected-error case is one strict CHECK_OP_ERROR: passes only if the op failed
 * with exactly the expected error. Returns whether the result was as expected.
 */
template <typename ResultType>
bool CheckCompletionResultStrict(const ResultType& Result, const TOptional<ResultType>& ExpectedError)
{
	if (!ExpectedError.IsSet())
	{
		CHECK_OP(Result);
		return Result.IsOk();
	}

	CHECK_OP_ERROR(Result, ExpectedError->GetErrorValue());
	return !Result.IsOk() && Result.GetErrorValue() == ExpectedError->GetErrorValue();
}

} // namespace UE::OnlineTests
