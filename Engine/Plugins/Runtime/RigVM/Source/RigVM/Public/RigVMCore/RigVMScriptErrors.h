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
}
