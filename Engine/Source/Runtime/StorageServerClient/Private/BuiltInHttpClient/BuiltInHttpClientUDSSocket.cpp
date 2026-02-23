// Copyright Epic Games, Inc. All Rights Reserved.

#include "BuiltInHttpClientUDSSocket.h"
#if !UE_BUILD_SHIPPING && PLATFORM_HAS_BSD_SOCKET_FEATURE_WINSOCKETS
#include "StorageServerConnection.h"
#include "Windows/AllowWindowsPlatformTypes.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <afunix.h>

// MSG_WAITALL is 0x8 on Windows, but 0x100 on other platforms.
// NOTE: copies low-level TranslateFlags from Sockets\Private\SocketSubsystemBSDPrivate.h.
inline int TranslateFlags(ESocketReceiveFlags::Type Flags)
{
	int TranslatedFlags = 0;

	if (Flags & ESocketReceiveFlags::Peek)
	{
		TranslatedFlags |= MSG_PEEK;
#if PLATFORM_HAS_BSD_SOCKET_FEATURE_MSG_DONTWAIT
		TranslatedFlags |= MSG_DONTWAIT;
#endif // PLATFORM_HAS_BSD_SOCKET_FEATURE_MSG_DONTWAIT
	}

	if (Flags & ESocketReceiveFlags::WaitAll)
	{
		TranslatedFlags |= MSG_WAITALL;
	}

	return TranslatedFlags;
}

FBuiltInHttpClientUDSSocket::FBuiltInHttpClientUDSSocket(uint64 InSocket)
	: Socket(InSocket)
{
}

FBuiltInHttpClientUDSSocket::~FBuiltInHttpClientUDSSocket()
{
	if (Socket != INVALID_SOCKET)
	{
		closesocket(Socket);
	}
}
bool FBuiltInHttpClientUDSSocket::Send(
	const uint8* Data,
	const uint64 DataSize)
{
	if (Socket == INVALID_SOCKET)
	{
		return false;
	}

	if (DataSize > INT_MAX)
	{
		return false;
	}

	int32 TotalBytesSent = 0;
	while (TotalBytesSent < (int64)DataSize)
	{
		int32 BytesSent = send(Socket, (const char*)Data, (int)DataSize, 0);
		if (BytesSent < 0)
		{
			return false;
		}
		TotalBytesSent += BytesSent;
	}

	return TotalBytesSent >= 0;
}

bool FBuiltInHttpClientUDSSocket::Recv(
	uint8* Data,
	const uint64 DataSize,
	uint64& BytesRead,
	ESocketReceiveFlags::Type ReceiveFlags)
{
	BytesRead = 0;

	if (Socket == INVALID_SOCKET)
	{
		return false;
	}
	
	if (DataSize > INT_MAX)
	{
		return false;
	}

	int ReadBytes = recv(Socket, (char*)Data, (int)DataSize, TranslateFlags(ReceiveFlags));

	// 0 means the socket is closed gracefully no more data incoming. 
	if (ReadBytes >= 0)
	{
		BytesRead = (uint64)ReadBytes;
		return true;
	}
	
	ReadBytes = 0;

	int Code = WSAGetLastError();
	if (Code == WSAEWOULDBLOCK)
		return true;

	return false;
}

bool FBuiltInHttpClientUDSSocket::HasPendingData(
	uint64& PendingDataSize) const
{
	PendingDataSize = 0;
	if (Socket == INVALID_SOCKET)
	{
		return false;
	}

#if PLATFORM_HAS_BSD_SOCKET_FEATURE_IOCTL
	// See if there is any pending data on the read socket
	uint32 DataAvailable = 0;
	if (ioctlsocket(Socket, FIONREAD, (u_long*)(&DataAvailable)) == 0)
	{
		PendingDataSize = DataAvailable;
		return (PendingDataSize > 0);
	}
	else
	{
		UE_LOG(LogStorageServerConnection, Fatal, TEXT("Call to obtain the pending data on socket failed"));
	}
#endif

	return false;
}

void FBuiltInHttpClientUDSSocket::Close()
{
	if (Socket != INVALID_SOCKET)
	{
		closesocket(Socket);
		Socket = INVALID_SOCKET;
	}
}

FBuiltInHttpClientUDSSocketPool::FBuiltInHttpClientUDSSocketPool(
	FString InServerAddr)
	: Address(InServerAddr)
{
}

FBuiltInHttpClientUDSSocketPool::~FBuiltInHttpClientUDSSocketPool()
{
	IBuiltInHttpClientSocket* Socket = nullptr;
	while ((Socket = SocketPool.Pop()) != nullptr)
	{
		delete Socket;
	}
}

IBuiltInHttpClientSocket* FBuiltInHttpClientUDSSocketPool::AcquireSocket(
	float /*TimeoutSeconds*/)
{
	IBuiltInHttpClientSocket* SocketWrapper = SocketPool.Pop();
	if (SocketWrapper)
	{
		return SocketWrapper;
	}

	SOCKET ListenSocket = socket(AF_UNIX, SOCK_STREAM, 0);
	if (ListenSocket == INVALID_SOCKET)
	{
		UE_LOG(LogStorageServerConnection, Error, TEXT("failed to create AF_UNIX socket"));
		return nullptr;
	}

	SOCKADDR_UN SocketAddress = { 0 };
	SocketAddress.sun_family = AF_UNIX;
	TExternalStringBuilder<char> Builder(SocketAddress.sun_path, UNIX_PATH_MAX);
	Builder.Append(*Address, Address.Len());

	if (connect(ListenSocket, (struct sockaddr*)&SocketAddress, sizeof(SOCKADDR_UN)) == -1)
	{
		UE_LOG(LogStorageServerConnection, Error, TEXT("connect failed: %s"), *Address);
		closesocket(ListenSocket);
		return nullptr;
	}

	return new FBuiltInHttpClientUDSSocket(ListenSocket);
}

void FBuiltInHttpClientUDSSocketPool::ReleaseSocket(
	IBuiltInHttpClientSocket* Socket,
	bool bKeepAlive)
{
	uint64 PendingDataSize = 0;
	if (bKeepAlive && !Socket->HasPendingData(PendingDataSize))
	{
		SocketPool.Push(Socket);
	}
	else
	{
		if (PendingDataSize > 0)
		{
			UE_LOG(LogStorageServerConnection, Fatal, TEXT("Socket was not fully drained"));
		}

		delete Socket;
	}
}

#include "Windows/HideWindowsPlatformTypes.h"
#endif // !UE_BUILD_SHIPPING && PLATFORM_HAS_BSD_SOCKET_FEATURE_WINSOCKETS
