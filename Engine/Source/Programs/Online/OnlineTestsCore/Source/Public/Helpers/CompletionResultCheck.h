// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
 * No expected error: CHECK_OP, passes only if the op succeeded. Expected error: CHECK_OP_ERROR, passes only if the op
 * failed with exactly the expected error (a success fails). Both CAPTURE the result; an INFO names the op, because
 * these run from completion callbacks outside any step's scope. Returns whether the result was as expected.
 */
template <typename OpType>
bool CheckCompletionResult(const UE::Online::TOnlineResult<OpType>& Result, const TOptional<UE::Online::TOnlineResult<OpType>>& ExpectedError)
{
	INFO("Op: " << StringCast<ANSICHAR>(OpType::Name).Get());
	if (!ExpectedError.IsSet())
	{
		CHECK_OP(Result);
		return Result.IsOk();
	}

	CHECK_OP_ERROR(Result, ExpectedError->GetErrorValue());
	return !Result.IsOk() && Result.GetErrorValue() == ExpectedError->GetErrorValue();
}

template <typename OpType>
UE_DEPRECATED(6.0, "CheckCompletionResultStrict had the same pass/fail as CheckCompletionResult, which now makes the same CHECK_OP_ERROR check; call CheckCompletionResult.")
bool CheckCompletionResultStrict(const UE::Online::TOnlineResult<OpType>& Result, const TOptional<UE::Online::TOnlineResult<OpType>>& ExpectedError)
{
	return CheckCompletionResult(Result, ExpectedError);
}

} // namespace UE::OnlineTests
