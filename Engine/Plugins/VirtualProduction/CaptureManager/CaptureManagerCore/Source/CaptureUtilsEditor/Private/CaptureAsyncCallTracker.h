// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Misc/Timespan.h"
#include "Templates/Function.h"

/**
 * The asynchronous calls still running, so they can be canceled and waited for before the editor exits: the exit
 * destroys every UObject, including the ones a running worker still uses.
 */
class FCaptureAsyncCallTracker
{
public:
	/**
	 * Records a running call under InKey. InCancel must only ask the call to stop. Returns false, recording nothing, once
	 * CancelAllAndWait has begun. Any thread.
	 */
	bool Add(const void* InKey, FString InName, TFunction<void()> InCancel);

	/** Forgets the call recorded under InKey, if any. Any thread. */
	void Remove(const void* InKey);

	/** Number of calls recorded. Any thread. */
	int32 Num() const;

	/**
	 * Refuses further calls, cancels every recorded one and blocks until each has been removed, logging the ones still
	 * running every InLogInterval. The calls must be able to finish without the calling thread.
	 */
	void CancelAllAndWait(FTimespan InLogInterval = FTimespan::FromSeconds(5.0));

private:
	struct FCall
	{
		FString Name;
		TFunction<void()> Cancel;
	};

	mutable FCriticalSection Lock;
	TMap<const void*, FCall> Calls;
	bool bClosed = false;
};
