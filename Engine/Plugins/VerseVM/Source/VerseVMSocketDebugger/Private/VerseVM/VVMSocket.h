// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SocketSubsystem.h"
#include "Sockets.h"

namespace Verse::SocketDebugger
{
struct ISocket
{
	virtual ~ISocket() = default;

	virtual bool Recv(uint8* Data, int32 Num, int32& BytesRead) = 0;

	virtual bool Send(const uint8* Data, int32 Num, int32& BytesSent) = 0;

	// Unblocks a `Recv` or `Send` in progress on another thread, after which both fail.  Unlike closing, the socket
	// isn't released, so its handle can't be reused by another socket while this one is still in use.
	virtual void Shutdown() = 0;
};

struct FSocket final : ISocket
{
	explicit FSocket(FUniqueSocket Socket)
		: Socket{::MoveTemp(Socket)}
	{
	}

	bool Recv(uint8* Data, int32 Num, int32& BytesRead) override
	{
		return Socket->Recv(Data, Num, BytesRead);
	}

	bool Send(const uint8* Data, int32 Num, int32& BytesSent) override
	{
		return Socket->Send(Data, Num, BytesSent);
	}

	void Shutdown() override
	{
		(void)Socket->Shutdown(ESocketShutdownMode::ReadWrite);
	}

private:
	FUniqueSocket Socket;
};
} // namespace Verse::SocketDebugger
