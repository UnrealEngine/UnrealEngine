// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BSDSocketTypes.h"
#include "CoreTypes.h"
#include <atomic>

#if HAS_EVENTLOOP_NOTIFIER_EVENTFD

namespace UE::EventLoop {

class FEventLoopNotifierEventFd
{
public:
	bool Init();
	void Shutdown();

	void Notify();
	void Clear();

	int32 GetFileDescriptorRead() const { return FileDescriptorRead; }

private:
	bool TryBeginWrite();
	void WriteNotification();

	int32 FileDescriptorRead = INVALID_SOCKET;
	std::atomic<bool> bNotified = false;

	/**
	 * Notify can be called from any thread while Shutdown closes the fd on the event loop thread.
	 * Shutdown sets bShutdownRequested so no new write starts, then waits for PendingWrites (writes
	 * queued or in flight) and bNotified (a notify still deciding whether to write) to clear before closing.
	 */
	std::atomic<bool> bShutdownRequested = false;
	std::atomic<int32> PendingWrites = 0;
};

/* UE::EventLoop */ }

#endif // HAS_EVENTLOOP_NOTIFIER_EVENTFD
