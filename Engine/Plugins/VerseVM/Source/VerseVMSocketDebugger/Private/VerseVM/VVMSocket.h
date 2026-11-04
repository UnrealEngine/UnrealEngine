// Copyright Epic Games, Inc. All Rights Reserved.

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

	// Unblocks a `Recv` or `Send` in progress on another thread.
	virtual void Close() = 0;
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

	void Close() override
	{
		(void)Socket->Close();
	}

private:
	FUniqueSocket Socket;
};
} // namespace Verse::SocketDebugger
