// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Logging/LogCategory.h"

namespace UE::RigVM
{
#if NO_LOGGING
	using FScriptErrorLogCategory = FNoLoggingCategory;
#else
	using FScriptErrorLogCategory = FLogCategoryBase;
#endif

	/** Raises a script error while a script frame is active on this thread, and fires an ensure otherwise. */
	RIGVM_API void RaiseScriptErrorOrEnsure(const FString& InMessage);

	/**
	 * Raises a script error while a script frame is active on this thread, and logs it as an error to InLogCategory
	 * otherwise. For a refusal native callers can expect, where RaiseScriptErrorOrEnsure's ensure would be wrong.
	 */
	RIGVM_API void RaiseScriptErrorOrLog(const FString& InMessage, const FScriptErrorLogCategory& InLogCategory);

	/**
	 * Raises a script warning while a script frame is active on this thread, and logs it as a warning to InLogCategory
	 * otherwise. For a call that completes with a reduced result, where RaiseScriptErrorOrLog would stop a script caller.
	 */
	RIGVM_API void RaiseScriptWarningOrLog(const FString& InMessage, const FScriptErrorLogCategory& InLogCategory);
}
