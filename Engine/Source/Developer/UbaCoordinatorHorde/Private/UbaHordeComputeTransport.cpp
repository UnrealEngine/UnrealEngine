// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaHordeComputeTransport.h"
#include "HAL/Event.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

FUbaHordeComputeTransport::FUbaHordeComputeTransport(const FHordeRemoteMachineInfo& MachineInfo, std::atomic<bool>& InHasErrors, FEvent* InCancelEvent)
	: Socket(nullptr)
	, bIsClosed(false)
	, bHasErrors(InHasErrors)
	, CancelEvent(InCancelEvent)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	Socket = SocketSubsystem->CreateSocket(TEXT("Stream"), TEXT(""));

	TSharedPtr<FInternetAddr> Address = SocketSubsystem->GetAddressFromString(MachineInfo.GetConnectionAddress());
	Address->SetPort(MachineInfo.GetConnectionPort().Port);

	// Non-blocking connect so shutdown can interrupt us. A blocking Connect() to a
	// dead/firewalled host blocks for ~21s on Windows, which holds up the agent thread's
	// destructor and in turn the manager's sequential join.
	if (!Socket->SetNonBlocking(true))
	{
		SocketSubsystem->DestroySocket(Socket);
		Socket = nullptr;
		return;
	}

	const bool bConnectInitiated = Socket->Connect(*Address);

	bool bConnected = false;
	if (bConnectInitiated)
	{
		constexpr int32 TotalTimeoutMs = 5000;
		constexpr int32 PollIntervalMs = 100;
		for (int32 ElapsedMs = 0; ElapsedMs < TotalTimeoutMs; ElapsedMs += PollIntervalMs)
		{
			if (CancelEvent && CancelEvent->Wait(0))
			{
				break;
			}
			if (Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromMilliseconds(PollIntervalMs)))
			{
				bConnected = (Socket->GetConnectionState() == SCS_Connected);
				break;
			}
		}
	}

	// Keep I/O non-blocking as well, including the nonce sent before the agent is published.
	// Close() can then leave the native handle alive until all users have joined.
	if (!bConnected)
	{
		UE_LOGF(LogUbaHorde, Display, "Failed to connect to Horde compute service [%ls]", *Address->ToString(true));
		SocketSubsystem->DestroySocket(Socket);
		Socket = nullptr;
	}
}

FUbaHordeComputeTransport::~FUbaHordeComputeTransport()
{
	if (Socket)
	{
		ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		SocketSubsystem->DestroySocket(Socket);
	}
}

// Sends data to the remote
size_t FUbaHordeComputeTransport::Send(const void* Data, size_t Size)
{
	while (IsValid())
	{
		int32 NumBytesSent = 0;
		if (Socket->Send((const uint8*)Data, Size, NumBytesSent))
		{
			return NumBytesSent;
		}
		if (ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLastErrorCode() != SE_EWOULDBLOCK)
		{
			bHasErrors = true;
			return 0;
		}
		Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromMilliseconds(100));
	}
	return 0;
}

// Receives data from the remote
size_t FUbaHordeComputeTransport::Recv(void* Data, size_t Size)
{
	while (IsValid())
	{
		int32 NumBytesRead = 0;
		if (!Socket->Recv((uint8*)Data, Size, NumBytesRead))
		{
			bHasErrors = true;
			return 0;
		}
		if (NumBytesRead > 0)
		{
			return NumBytesRead;
		}
		// FSocket reports a non-blocking receive with no data as success with zero bytes.
		Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(100));
	}
	return 0;
}

// Indicates to the remote that no more data will be sent.
void FUbaHordeComputeTransport::MarkComplete()
{
}

// Indicates that no more data will be sent or received, and that any blocking reads/writes should stop.
void FUbaHordeComputeTransport::Close()
{
	if (!bIsClosed.exchange(true) && Socket)
	{
		// The destructor closes the handle after the compute threads have joined. Keeping
		// it stable here avoids racing FSocket::Close against Send/Recv/Wait.
		Socket->Shutdown(ESocketShutdownMode::ReadWrite);
	}
}

bool FUbaHordeComputeTransport::IsValid() const
{
	return Socket != nullptr && !bHasErrors.load() && !bIsClosed.load() && !(CancelEvent && CancelEvent->Wait(0));
}
