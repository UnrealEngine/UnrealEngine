// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include <atomic>

namespace UE::Fork::Private
{
	/**
	 * True only while the scheduler creates its pre-fork task workers on this thread (see -PreForkTaskWorkers in TaskGraph.cpp).
	 * The non-forkable FThreads that this thread creates then are real threads, and the scheduler stops them before the fork.
	 * Thread local, so FThreads that other threads create meanwhile stay as they are.
	 */
	extern thread_local bool GCreatePreForkThreads;

	/** True while the pre-fork task workers run, see FPreForkTaskScope */
	extern std::atomic<bool> GPreForkTaskWorkersRunning;

	/** Returns true if a task launched on this thread can run on the pre-fork task workers, see FPreForkTaskScope */
	bool IsInPreForkTaskScope();
}
