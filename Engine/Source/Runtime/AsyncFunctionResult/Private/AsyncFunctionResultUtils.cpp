// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"

namespace UE::AsyncFunctionResult
{
	FString FormatFailure(const TCHAR* FunctionName, bool bCanceled, const FText& FailReason)
	{
		if (bCanceled)
		{
			return FString::Printf(TEXT("%s: the operation was canceled."), FunctionName);
		}
		if (FailReason.IsEmpty())
		{
			return FString::Printf(TEXT("%s: the operation failed; see the log for details."), FunctionName);
		}
		return FString::Printf(TEXT("%s: %s"), FunctionName, *FailReason.ToString());
	}
}
