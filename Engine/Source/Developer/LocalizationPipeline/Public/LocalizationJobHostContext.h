// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

namespace UE::Localization::Pipeline
{

/** Hooks a host can supply when it runs a localization job in its own process. All optional: a job given none of
 * these runs exactly as it would standalone. */
struct FJobHostContext
{
	/** Optional override for the message of the overall localization slow task */
	TOptional<FText> SlowTaskMessageOverride;

	/** Callback used to perform additional tick tasks while the job runs */
	TFunction<void()> TickCallback;

	/** Callback used to allow user termination of the job */
	TFunction<bool()> WasAbortRequestedCallback;

	/** If true, the provided TickCallback and WasAbortRequestedCallback are both thread-safe and we are allowed to run steps in parallel */
	bool bIsThreadSafe = false;

	bool IsThreadSafe() const
	{
		return bIsThreadSafe || (!TickCallback && !WasAbortRequestedCallback);
	}

	void RunTick() const
	{
		if (TickCallback)
		{
			TickCallback();
		}
	}

	bool ShouldAbort() const
	{
		return WasAbortRequestedCallback && WasAbortRequestedCallback();
	}
};

}
