// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "HAL/PlatformAffinity.h"

class FRunnable;
class FRunnableThread;

namespace UE::Fork
{
	/**
	 * The parent of a forking server runs with -nothreading, but it can run some threads until it forks (see -PreForkTaskWorkers
	 * and -PreForkThreadedIo). They stop in phases, because each phase can still need the threads of the later phases.
	 */
	enum class EPreForkThreadStopPhase : uint8
	{
		/** Finishes the loading that is in progress, which needs IO and task workers */
		AsyncLoading,
		/** The IO dispatcher completes its pending requests, which needs the file backend and task workers */
		IoDispatcher,
		IoBackend,
		TaskWorkers,
		Count
	};

	/** The pre-fork threads stop in handlers of these delegates, because no thread may be alive at fork */
	CORE_API FSimpleMulticastDelegate& OnStopPreForkThreads(EPreForkThreadStopPhase Phase);

	/**
	 * Broadcasts OnStopPreForkThreads for each phase in order, the first time it is called. Call it on the game thread before
	 * the fork preparation tears down what loads in flight still need, such as mounted paks: an unmount fails those loads, as in
	 * any multithreaded process. FPlatformProcess::WaitAndFork and the forkable thread check at OnParentPreFork also call it, for
	 * callers without their own fork preparation.
	 */
	CORE_API void StopPreForkThreads();

	/**
	 * Creates a real thread wherever FForkProcessHelper::CreateForkableThread can, also in a -nothreading parent of a forking
	 * server before it forks. There it is a pre-fork thread, which the caller must stop in an OnStopPreForkThreads handler.
	 */
	CORE_API FRunnableThread* CreatePreForkThread(FRunnable* Runnable, const TCHAR* ThreadName, uint32 StackSize, EThreadPriority Priority, uint64 AffinityMask);

	/**
	 * Code in a -nothreading process can depend on a launched task running right away on the launching thread. So while the
	 * pre-fork task workers run (-PreForkTaskWorkers), a task runs on them only if the thread that makes it ready to run is
	 * a worker or is in this scope. Other tasks run on that thread as before.
	 */
	class FPreForkTaskScope
	{
	public:
		CORE_API FPreForkTaskScope();
		CORE_API ~FPreForkTaskScope();

		FPreForkTaskScope(const FPreForkTaskScope&) = delete;
		FPreForkTaskScope& operator=(const FPreForkTaskScope&) = delete;
	};
}
