// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EventLoop/BSDSocket/EventLoopNotifierEventFd.h"

#include "Async/Async.h"
#include "EventLoop/EventLoopLog.h"
#include "HAL/PlatformProcess.h"
#include "Misc/QueuedThreadPool.h"
#include "Stats/Stats.h"

#if HAS_EVENTLOOP_NOTIFIER_EVENTFD
#include "BSDSocketTypesPrivate.h"

namespace UE::EventLoop {

bool FEventLoopNotifierEventFd::Init()
{
	FileDescriptorRead = eventfd(0, EFD_NONBLOCK);
	bNotified = false;
	bShutdownRequested = false;
	PendingWrites = 0;
	return FileDescriptorRead != INVALID_SOCKET;
}

void FEventLoopNotifierEventFd::Shutdown()
{
	// Waiting for PendingWrites alone is not enough: a notify could start a write just after the wait.
	// Request shutdown first, so any write that starts after this point sees it and backs out, then wait
	// for the ones already started, so none can write to the closed fd or touch this object once the
	// owner destroys it. Must stay in this order; TryBeginWrite does the mirror image.
	// bNotified is also waited on: a notify that has set it but not yet counted itself in PendingWrites
	// still accesses this object, whether it goes on to write or backs out.
	bShutdownRequested = true;
	while (PendingWrites != 0 || bNotified)
	{
		FPlatformProcess::Yield();
	}

	if (FileDescriptorRead != INVALID_SOCKET)
	{
		close(FileDescriptorRead);
		FileDescriptorRead = INVALID_SOCKET;
	}
}

void FEventLoopNotifierEventFd::Notify()
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FEventLoopNotifierEventFd_Notify);

	if (!TryBeginWrite())
	{
		return;
	}

#if UE_PLATFORM_EVENTFD_WRITES_ARE_SLOW
	// eventfd_write is slow enough here to stall the calling thread, which can be the game thread.
	if (GIOThreadPool)
	{
		AsyncPool(*GIOThreadPool, [this]() { WriteNotification(); });
		return;
	}
#endif

	WriteNotification();
}

bool FEventLoopNotifierEventFd::TryBeginWrite()
{
	// When Notify() get called several times in same frame, we only need to notify once
	if (bNotified.exchange(true))
	{
		return false;
	}

	// Count the write before checking for shutdown, so Shutdown either sees it and waits, or it sees
	// bShutdownRequested and backs out. Must stay in this order; Shutdown does the mirror image.
	++PendingWrites;
	if (bShutdownRequested)
	{
		// Clearing bNotified must be the last access to this object, since Shutdown waits on it
		--PendingWrites;
		bNotified = false;
		return false;
	}

	return true;
}

void FEventLoopNotifierEventFd::WriteNotification()
{
	// Cleared before writing, so a notify for work queued after the loop has woken up and drained
	// triggers its own write instead of being coalesced into this one and lost.
	bNotified = false;

	if (eventfd_write(FileDescriptorRead, 1) == SOCKET_RESULT_FAILED)
	{
		int Err = errno;
		UE_CLOGF(Err != EAGAIN, LogEventLoop, Warning, "Failed to notify by event_fd_write %d with error %d", FileDescriptorRead, Err);
	}

	--PendingWrites;
}

void FEventLoopNotifierEventFd::Clear()
{
	eventfd_t Value = 0;
	ensure(eventfd_read(FileDescriptorRead, &Value) != SOCKET_RESULT_FAILED);
}

/* UE::EventLoop */ }

#endif // HAS_EVENTLOOP_NOTIFIER_EVENTFD

