// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dom/JsonValue.h"

#include "SocketSubsystem.h"
#include "Sockets.h"

namespace Verse::SocketDebugger
{
struct FConnection
{
	virtual ~FConnection() = default;

	virtual bool Recv(uint8* Data, int32 Num, int32& BytesRead) = 0;

	virtual bool Send(const uint8* Data, int32 Num, int32& BytesSent) = 0;

	// Unblocks a `Recv` or `Send` in progress on another thread.
	virtual void Close() = 0;
};

struct FSocketConnection final : FConnection
{
	explicit FSocketConnection(FUniqueSocket Socket)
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

TOptional<uint32> RecvUint32BE(FConnection&);

bool SendUint32BE(FConnection&, uint32);

TUniquePtr<char[]> RecvCharArray(FConnection&, uint32);

TOptional<FString> RecvString(FConnection&);

bool SendString(FCriticalSection*, FConnection&, const FString&);

TSharedPtr<FJsonValue> RecvJsonValue(FConnection&);

bool SendJsonObject(FCriticalSection*, FConnection&, const TSharedRef<FJsonObject>&);
} // namespace Verse::SocketDebugger
