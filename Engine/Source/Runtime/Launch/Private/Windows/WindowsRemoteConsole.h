// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RemoteConsoleServer.h"

#if WITH_REMOTE_CONSOLE_SERVER

#include "CoreMinimal.h"

class FSocket;

/**
 * TCP transport adapter for FRemoteConsoleServer on Windows.
 *
 * Wraps a connected FSocket.
 */
class FWindowsTcpTransport : public FRemoteConsoleServer::ITransport
{
public:

	explicit FWindowsTcpTransport(FSocket* InSocket);

	/** Push back already-received data so HandleConnection can parse it. */
	void PushBack(const char* Buffer, int32 BufferSize);

	virtual bool Send(const char* Buffer, int32 BufferSize) override;
	virtual int32 Recv(char* Buffer, int32 BufferSize, int32 TimeoutMs = -1) override;

private:

	bool IsValid() const { return Socket != nullptr; }

	FSocket* Socket = nullptr;
	TArray<char> PushBackData;
};

#endif // WITH_REMOTE_CONSOLE_SERVER
