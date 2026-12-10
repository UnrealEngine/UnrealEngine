// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EventLoop/BSDSocket/EventLoopNotifierSocket.h"
#include "BSDSocketTypesPrivate.h"
#include "EventLoop/EventLoopLog.h"
#include "HAL/PlatformProcess.h"
#include "Stats/Stats.h"

#if PLATFORM_HAS_BSD_SOCKETS && !PLATFORM_HAS_BSD_SOCKET_FEATURE_WINSOCKETS

namespace UE::EventLoop {

namespace EventLoopNotifierSocket
{

static void SetSocketNonBlock(int32 FileDescriptor)
{
	int32 Flags = fcntl(FileDescriptor, F_GETFL, 0);
	fcntl(FileDescriptor, F_SETFL, O_NONBLOCK | Flags );
}

static void LogInitFailure(const ANSICHAR* Step)
{
	int Err = errno;
	UE_LOGF(LogEventLoop, Warning, "Socket notifier init failed to %s with error %d", Step, Err);
}

}

bool FEventLoopNotifierSocket::Init()
{
	bNotified = false;
	bShutdownRequested = false;
	PendingWrites = 0;

	// TODO: Validate and handle the case for socket recreation in case of suspend and resume

	// TODO: Investigate if it's possible to use pipe or IPPROTO_RAW, or socketpair instead
	FileDescriptorListener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (FileDescriptorListener == INVALID_SOCKET)
	{
		EventLoopNotifierSocket::LogInitFailure("create listener socket");
		return false;
	}
	sockaddr_in AddrIn;
	memset(&AddrIn, 0, sizeof(AddrIn));
	AddrIn.sin_family = AF_INET;
	AddrIn.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	AddrIn.sin_port = 0;

	if (bind(FileDescriptorListener, reinterpret_cast<sockaddr*>(&AddrIn), sizeof(AddrIn)) == SOCKET_RESULT_FAILED)
	{
		EventLoopNotifierSocket::LogInitFailure("bind listener socket");
		close(FileDescriptorListener);
		FileDescriptorListener = INVALID_SOCKET;

		return false;
	}

	if (listen(FileDescriptorListener, /*backlog*/1) == SOCKET_RESULT_FAILED)
	{
		EventLoopNotifierSocket::LogInitFailure("listen");
		close(FileDescriptorListener);
		FileDescriptorListener = INVALID_SOCKET;

		return false;
	}

	EventLoopNotifierSocket::SetSocketNonBlock(FileDescriptorListener);




	// TODO: Set the write buffer to 1
	sockaddr Addr;
	memset(&Addr, 0, sizeof(Addr));

	socklen_t AddrLen = sizeof(Addr);
	getsockname(FileDescriptorListener, &Addr, &AddrLen);

	FileDescriptorRead = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (FileDescriptorRead == INVALID_SOCKET)
	{
		EventLoopNotifierSocket::LogInitFailure("create read socket");
		close(FileDescriptorListener);
		FileDescriptorListener = INVALID_SOCKET;
		return false;
	}
	if (connect(FileDescriptorRead, &Addr, sizeof(Addr)) == SOCKET_RESULT_FAILED)
	{
		EventLoopNotifierSocket::LogInitFailure("connect read socket");
		close(FileDescriptorListener);
		FileDescriptorListener = INVALID_SOCKET;

		close(FileDescriptorRead);
		FileDescriptorRead = INVALID_SOCKET;
		return false;
	}

	EventLoopNotifierSocket::SetSocketNonBlock(FileDescriptorRead);




	// TODO: Set the read buffer to 1
	// On some platforms the connection is not yet queued on the listener when connect returns, so accept
	// reports EAGAIN; retry the non-blocking accept briefly instead of failing on the first try.
	constexpr int32 MaxAcceptAttempts = 100;
	for (int32 AcceptAttempt = 1; ; ++AcceptAttempt)
	{
		FileDescriptorWrite = accept(FileDescriptorListener, NULL, NULL);
		if (FileDescriptorWrite != INVALID_SOCKET || errno != EAGAIN || AcceptAttempt == MaxAcceptAttempts)
		{
			break;
		}
		FPlatformProcess::Sleep(0.001f);
	}
	if (FileDescriptorWrite == INVALID_SOCKET)
	{
		EventLoopNotifierSocket::LogInitFailure("accept write socket");
		close(FileDescriptorListener);
		FileDescriptorListener = INVALID_SOCKET;

		close(FileDescriptorRead);
		FileDescriptorRead = INVALID_SOCKET;
		return false;
	}

	EventLoopNotifierSocket::SetSocketNonBlock(FileDescriptorWrite);




	return true;
}

void FEventLoopNotifierSocket::Shutdown()
{
	// Same handshake as FEventLoopNotifierEventFd::Shutdown: request shutdown first so any write that
	// starts after this point sees it and backs out, then wait for the ones already started and for a
	// notify still deciding whether to write, so none can write to a closed fd or touch this object once
	// the owner destroys it. Must stay in this order; TryBeginWrite does the mirror image.
	bShutdownRequested = true;
	while (PendingWrites != 0 || bNotified)
	{
		FPlatformProcess::Yield();
	}

	if (FileDescriptorWrite != INVALID_SOCKET)
	{
		close(FileDescriptorWrite);
		FileDescriptorWrite = INVALID_SOCKET;
	}

	if (FileDescriptorRead != INVALID_SOCKET)
	{
		close(FileDescriptorRead);
		FileDescriptorRead = INVALID_SOCKET;
	}

	if (FileDescriptorListener != INVALID_SOCKET)
	{
		close(FileDescriptorListener);
		FileDescriptorListener = INVALID_SOCKET;
	}
}

void FEventLoopNotifierSocket::Notify()
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FEventLoopNotifierSocket_Notify);

	if (TryBeginWrite())
	{
		WriteNotification();
	}
}

bool FEventLoopNotifierSocket::TryBeginWrite()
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

void FEventLoopNotifierSocket::WriteNotification()
{
	// Cleared before writing, so a notify for work queued after the loop has woken up and drained
	// triggers its own write instead of being coalesced into this one and lost.
	bNotified = false;

	// Safe to read without a lock: Shutdown only closes the fd once this write is no longer pending
	if (FileDescriptorWrite != INVALID_SOCKET)
	{
		// TODO: A failure to write may not be critical. Its possible that the receive buffer is just full. 
		// The notifier just cares that the socket is set to a readable state.
		if (write(FileDescriptorWrite, "1", 1) == SOCKET_RESULT_FAILED)
		{
			int Err = errno;
			UE_CLOGF(Err != EAGAIN, LogEventLoop, Warning, "Failed to notify by socket fd write %d with error %d", FileDescriptorWrite, Err);
		}
	}

	--PendingWrites;
}

void FEventLoopNotifierSocket::Clear()
{
	if (FileDescriptorRead != INVALID_SOCKET)
	{
		char Buffer[1];
		ensure(read(FileDescriptorRead, &Buffer[0], 1) != SOCKET_RESULT_FAILED);
	}
}

/* UE::EventLoop */ }

#endif // PLATFORM_HAS_BSD_SOCKETS && !PLATFORM_HAS_BSD_SOCKET_FEATURE_WINSOCKETS

