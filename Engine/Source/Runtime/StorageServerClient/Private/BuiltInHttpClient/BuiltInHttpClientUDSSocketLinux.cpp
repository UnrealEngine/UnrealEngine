// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BuiltInHttpClientUDSSocket.h"

#if !UE_BUILD_SHIPPING && PLATFORM_LINUX

#include "Containers/StringConv.h"
#include "StorageServerConnection.h"

#include <cerrno>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

bool FBuiltInHttpClientUDSSocket::Send(const uint8* Data, uint64 DataSize)
{
	while (DataSize > 0)
	{
		const ssize_t Sent = ::send(Socket, Data, FMath::Min<uint64>(DataSize, MAX_int32), MSG_NOSIGNAL);
		if (Sent < 0 && errno == EINTR)
		{
			continue;
		}
		if (Sent <= 0)
		{
			return false;
		}

		Data += Sent;
		DataSize -= Sent;
	}
	return true;
}

bool FBuiltInHttpClientUDSSocket::Recv(uint8* Data, uint64 DataSize, uint64& BytesRead, ESocketReceiveFlags::Type ReceiveFlags)
{
	int Flags = 0;
	if (ReceiveFlags & ESocketReceiveFlags::Peek)
	{
		Flags |= MSG_PEEK;
	}
	if (ReceiveFlags & ESocketReceiveFlags::WaitAll)
	{
		Flags |= MSG_WAITALL;
	}

	ssize_t Received;
	do
	{
		Received = ::recv(Socket, Data, FMath::Min<uint64>(DataSize, MAX_int32), Flags);
	} while (Received < 0 && errno == EINTR);

	BytesRead = Received > 0 ? Received : 0;
	return Received > 0;
}

bool FBuiltInHttpClientUDSSocket::HasPendingData(uint64& PendingDataSize) const
{
	int Available = 0;
	if (::ioctl(Socket, FIONREAD, &Available) != 0)
	{
		// AcquireSocket checks for unread data and hangup with poll before reuse.
		UE_LOGF(LogStorageServerConnection, Warning, "Failed to query pending Unix socket data (errno %d)", errno);
		PendingDataSize = 0;
		return false;
	}
	PendingDataSize = Available;
	return PendingDataSize > 0;
}

void FBuiltInHttpClientUDSSocket::Close()
{
	if (Socket >= 0)
	{
		::close(Socket);
		Socket = -1;
	}
}

bool FBuiltInHttpClientUDSSocket::IsAlive() const
{
	// An idle keep-alive socket has neither unread data nor a hangup.
	pollfd Descriptor{ Socket, POLLIN, 0 };
	return Socket >= 0 && ::poll(&Descriptor, 1, 0) == 0;
}

IBuiltInHttpClientSocket* FBuiltInHttpClientUDSSocketPool::Connect(float TimeoutSeconds) const
{
	sockaddr_un SocketAddress{};
	SocketAddress.sun_family = AF_UNIX;
	const FTCHARToUTF8 Path(*Address);
	if (Path.Length() >= sizeof(SocketAddress.sun_path))
	{
		UE_LOGF(LogStorageServerConnection, Error, "Unix socket path is too long: %ls", *Address);
		return nullptr;
	}
	FMemory::Memcpy(SocketAddress.sun_path, Path.Get(), Path.Length() + 1);

	const int Handle = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (Handle < 0)
	{
		UE_LOGF(LogStorageServerConnection, Error, "Failed to create Unix socket (errno %d)", errno);
		return nullptr;
	}
	TUniquePtr<FBuiltInHttpClientUDSSocket> Client = MakeUnique<FBuiltInHttpClientUDSSocket>(Handle);

	// Linux applies SO_SNDTIMEO to a blocking AF_UNIX connect when the accept queue is full.
	timeval Timeout{};
	if (TimeoutSeconds > 0)
	{
		const int64 Microseconds = FMath::Max<int64>(1, int64(double(TimeoutSeconds) * 1000000));
		Timeout.tv_sec = Microseconds / 1000000;
		Timeout.tv_usec = Microseconds % 1000000;
		if (::setsockopt(Handle, SOL_SOCKET, SO_SNDTIMEO, &Timeout, sizeof(Timeout)) != 0)
		{
			UE_LOGF(LogStorageServerConnection, Error, "Failed to set connect timeout for Unix socket %ls (errno %d)", *Address, errno);
			return nullptr;
		}
	}

	if (::connect(Handle, reinterpret_cast<const sockaddr*>(&SocketAddress), sizeof(SocketAddress)) != 0)
	{
		UE_LOGF(LogStorageServerConnection, Error, "Failed to connect to Unix socket %ls (errno %d)", *Address, errno);
		return nullptr;
	}

	if (TimeoutSeconds > 0)
	{
		// Subsequent requests may reuse this socket without a connect timeout.
		Timeout = {};
		if (::setsockopt(Handle, SOL_SOCKET, SO_SNDTIMEO, &Timeout, sizeof(Timeout)) != 0)
		{
			UE_LOGF(LogStorageServerConnection, Error, "Failed to clear send timeout for Unix socket %ls (errno %d)", *Address, errno);
			return nullptr;
		}
	}
	return Client.Release();
}

#endif // !UE_BUILD_SHIPPING && PLATFORM_LINUX
