// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreGlobals.h"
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

	/**
	 * For a host that runs the job on another thread while its game thread keeps ticking: runs the function on the game
	 * thread and returns once it has. Revision control can only be driven from there, so with this a run off the game
	 * thread hands each revision control operation over to it, instead of refusing to use revision control at all.
	 * Must not be set by a host whose game thread waits on the job, which would never get to run the function.
	 */
	TFunction<void(TFunctionRef<void()>)> RunOnGameThreadCallback;

	/** Runs the function here when this is the game thread or the host supplied no way to reach it, else on the game thread. */
	void RunOnGameThread(TFunctionRef<void()> Function) const
	{
		if (IsInGameThread() || !RunOnGameThreadCallback)
		{
			Function();
		}
		else
		{
			RunOnGameThreadCallback(Function);
		}
	}
};

}
