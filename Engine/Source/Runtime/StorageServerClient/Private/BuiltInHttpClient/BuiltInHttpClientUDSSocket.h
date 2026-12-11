// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BuiltInHttpClient.h"
#include "Containers/LockFreeList.h"

#define UE_STORAGE_SERVER_HAS_UDS (PLATFORM_HAS_BSD_SOCKET_FEATURE_WINSOCKETS || PLATFORM_LINUX)

#if !UE_BUILD_SHIPPING && UE_STORAGE_SERVER_HAS_UDS

class FBuiltInHttpClientUDSSocket : public IBuiltInHttpClientSocket
{
public:
#if PLATFORM_HAS_BSD_SOCKET_FEATURE_WINSOCKETS
	using FSocketHandle = uint64;
#else
	using FSocketHandle = int;
#endif

	explicit FBuiltInHttpClientUDSSocket(FSocketHandle InSocket);
	virtual ~FBuiltInHttpClientUDSSocket() override;

	virtual bool Send(
		const uint8* Data, 
		const uint64 DataSize) override;

	virtual bool Recv(
		uint8* Data, 
		const uint64 DataSize, 
		uint64& BytesRead, 
		ESocketReceiveFlags::Type ReceiveFlags) override;

	virtual bool HasPendingData(
		uint64& PendingDataSize) const override;

	virtual void Close() override;

	virtual bool IsAlive() const override;

private:
	FSocketHandle Socket;
};

class FBuiltInHttpClientUDSSocketPool : public IBuiltInHttpClientSocketPool
{
public:
	FBuiltInHttpClientUDSSocketPool(FString InServerAddr);
	virtual ~FBuiltInHttpClientUDSSocketPool() override;

	virtual IBuiltInHttpClientSocket* AcquireSocket(
		float TimeoutSeconds = -1.f) override;
	
	virtual void ReleaseSocket(
		IBuiltInHttpClientSocket* Socket, 
		bool bKeepAlive) override;

private:
	IBuiltInHttpClientSocket* Connect(float TimeoutSeconds) const;

	const FString Address;
	TLockFreePointerListUnordered<IBuiltInHttpClientSocket, PLATFORM_CACHE_LINE_SIZE> SocketPool;
};

#endif