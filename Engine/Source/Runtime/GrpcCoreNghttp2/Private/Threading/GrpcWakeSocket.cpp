// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Threading/GrpcWakeSocket.h"

#include "GrpcCoreNghttp2/GrpcCoreNghttp2Module.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/ScopeLock.h"
#include "Misc/Timespan.h"
#include "SocketSubsystem.h"
#include "SocketTypes.h"
#include "Sockets.h"

namespace UE::Grpc::Nghttp2
{
TUniquePtr<FGrpcWakeSocket> FGrpcWakeSocket::Create(ISocketSubsystem& Subsystem, FString* OutFailureReason, bool* bOutTransientFailure)
{
	ECreateFailure Failure = ECreateFailure::None;
	FString Reason;
	TUniquePtr<FGrpcWakeSocket> Wake;
	// A setup call failing with a transient resource error usually succeeds again within milliseconds (Win64: bind()
	// and the implicit bind of connect() intermittently return WSAENOBUFS for a loopback UDP socket, also seen by
	// unrelated processes at the same moments): retry after a short pause instead of giving up on the readiness wait.
	for (int32 Retry = 0;; ++Retry)
	{
		Wake = CreatePair(Subsystem, true, Failure, Reason);
		if (Wake.IsValid() || Failure != ECreateFailure::TransientSetup || Retry >= MaxTransientSetupRetries)
		{
			break;
		}
		UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC wake socket: transient setup error (%ls); retrying", *Reason);
		FPlatformProcess::Sleep(TransientSetupRetryDelaySeconds);
	}
	if (!Wake.IsValid() && Failure == ECreateFailure::SelfTest)
	{
		// A fresh pair with an unconnected receive socket: covers a platform whose UDP connect() filters the loopback
		// datagrams differently (stray loopback datagrams then only cost an extra loop pass), and is a second attempt
		// after a transient loss of the self-test datagram.
		UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC wake socket: connected pair failed its self-test (%ls); retrying with an unconnected receive socket", *Reason);
		FString UnconnectedReason;
		Wake = CreatePair(Subsystem, false, Failure, UnconnectedReason);
		Reason = FString::Printf(TEXT("connected pair: %s; unconnected pair: %s"), *Reason, *UnconnectedReason);
	}
	if (!Wake.IsValid())
	{
		if (OutFailureReason != nullptr)
		{
			*OutFailureReason = MoveTemp(Reason);
		}
		if (bOutTransientFailure != nullptr)
		{
			*bOutTransientFailure = Failure == ECreateFailure::TransientSetup || Failure == ECreateFailure::SelfTest;
		}
	}
	return Wake;
}

TUniquePtr<FGrpcWakeSocket> FGrpcWakeSocket::CreatePair(ISocketSubsystem& Subsystem, bool bConnectRecv, ECreateFailure& OutFailure, FString& OutReason)
{
	OutFailure = ECreateFailure::None;
	TUniquePtr<FGrpcWakeSocket> Wake(new FGrpcWakeSocket(Subsystem));
	// The failed step plus the socket error it left (read right after the failing call, before any other socket call).
	// Setup steps report Setup, or TransientSetup for a resource shortage; the self-test overrides it with SelfTest.
	auto Fail = [&Subsystem, &OutFailure, &OutReason](const TCHAR* Step, ESocketErrors Error)
	{
		OutFailure = Error == SE_ENOBUFS ? ECreateFailure::TransientSetup : ECreateFailure::Setup;
		OutReason = FString::Printf(TEXT("%s (%s)"), Step, Subsystem.GetSocketError(Error));
		UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC wake socket: %ls", *OutReason);
	};

	Wake->RecvSocket = Subsystem.CreateSocket(NAME_DGram, TEXT("GrpcTransportWakeRecv"), FNetworkProtocolTypes::IPv4);
	if (Wake->RecvSocket == nullptr)
	{
		Fail(TEXT("CreateSocket (receive) failed"), Subsystem.GetLastErrorCode());
		return nullptr;
	}
	Wake->SendSocket = Subsystem.CreateSocket(NAME_DGram, TEXT("GrpcTransportWakeSend"), FNetworkProtocolTypes::IPv4);
	if (Wake->SendSocket == nullptr)
	{
		Fail(TEXT("CreateSocket (send) failed"), Subsystem.GetLastErrorCode());
		return nullptr; // the destructor destroys the receive socket
	}

	TSharedRef<FInternetAddr> BindAddr = Subsystem.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	BindAddr->SetLoopbackAddress();
	BindAddr->SetPort(0);
	if (!Wake->RecvSocket->Bind(*BindAddr))
	{
		Fail(TEXT("bind failed"), Subsystem.GetLastErrorCode());
		return nullptr;
	}
	if (!Wake->RecvSocket->SetNonBlocking(true) || !Wake->SendSocket->SetNonBlocking(true))
	{
		Fail(TEXT("non-blocking setup failed"), Subsystem.GetLastErrorCode());
		return nullptr;
	}
	const int32 Port = Wake->RecvSocket->GetPortNo();
	if (Port <= 0)
	{
		Fail(TEXT("no bound port"), Subsystem.GetLastErrorCode());
		return nullptr;
	}
	Wake->RecvAddr = Subsystem.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Wake->RecvAddr->SetLoopbackAddress();
	Wake->RecvAddr->SetPort(Port);
	// Connected UDP: send() skips the per-datagram route and filter lookup of sendto().
	if (!Wake->SendSocket->Connect(*Wake->RecvAddr))
	{
		Fail(TEXT("connect failed"), Subsystem.GetLastErrorCode());
		return nullptr;
	}

	// Connect the receive socket to the send socket's address (connect() bound the send socket to an ephemeral
	// loopback port): the receive socket then accepts datagrams from the send socket only.
	bool bRecvConnected = false;
	if (bConnectRecv)
	{
		const int32 SendPort = Wake->SendSocket->GetPortNo();
		if (SendPort > 0)
		{
			TSharedRef<FInternetAddr> SendAddr = Subsystem.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
			SendAddr->SetLoopbackAddress();
			SendAddr->SetPort(SendPort);
			bRecvConnected = Wake->RecvSocket->Connect(*SendAddr);
		}
		if (!bRecvConnected)
		{
			UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC wake socket: receive socket left unconnected (send port %d)", SendPort);
		}
	}

	// Self-test: one datagram must arrive, otherwise waits would only end at the safety-net timeout.
	const uint64 SendsBefore = Wake->SendCount.load();
	Wake->Notify();
	const bool bSelfTestSent = Wake->SendCount.load() != SendsBefore;
	const double WaitStart = FPlatformTime::Seconds();
	if (!Wake->RecvSocket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(500.0)))
	{
		// Waited time: about 500 ms is a timeout (datagram lost or delayed), near 0 a wait error.
		const ESocketErrors Error = Subsystem.GetLastErrorCode();
		const double WaitMs = (FPlatformTime::Seconds() - WaitStart) * 1000.0;
		Fail(*FString::Printf(TEXT("self-test datagram not readable (sent %d, waited %.0f ms, receive socket connected %d)"), int32(bSelfTestSent), WaitMs, int32(bRecvConnected)), Error);
		OutFailure = ECreateFailure::SelfTest;
		return nullptr;
	}
	if (Wake->Drain() <= 0)
	{
		const ESocketErrors Error = Subsystem.GetLastErrorCode();
		Fail(*FString::Printf(TEXT("self-test datagram readable but recv returned nothing (sent %d, receive socket connected %d)"), int32(bSelfTestSent), int32(bRecvConnected)), Error);
		OutFailure = ECreateFailure::SelfTest;
		return nullptr;
	}
	return Wake;
}

FGrpcWakeSocket::~FGrpcWakeSocket()
{
	Shutdown();
}

void FGrpcWakeSocket::Shutdown()
{
	FSocket* LocalSend = nullptr;
	{
		FScopeLock Lock(&SendLock);
		LocalSend = SendSocket;
		SendSocket = nullptr; // Notify sees null under the lock from here on
	}
	if (LocalSend != nullptr)
	{
		LocalSend->Close();
		Subsystem.DestroySocket(LocalSend);
	}
	if (RecvSocket != nullptr)
	{
		RecvSocket->Close();
		Subsystem.DestroySocket(RecvSocket);
		RecvSocket = nullptr;
	}
}

void FGrpcWakeSocket::Notify()
{
	if (bPending.exchange(true))
	{
		return; // a datagram is already on its way (or pending); Drain clears the flag after reading it
	}
	if (bLoseSendsForTesting.load())
	{
		return; // simulated datagram that was sent and lost: the flag stays set
	}
	bool bSent = false;
	{
		FScopeLock Lock(&SendLock);
		if (SendSocket == nullptr)
		{
			return; // shut down: nobody waits any more
		}
		if (!bFailSendsForTesting.load())
		{
			static const uint8 Byte = 1;
			int32 Sent = 0;
			bSent = SendSocket->Send(&Byte, 1, Sent) && Sent == 1;
		}
	}
	if (bSent)
	{
		SendCount.fetch_add(1);
		return;
	}
	// Usually the receive buffer is full, i.e. datagrams are already pending and the waiter will wake. Let the
	// next Notify try again; the waiter's safety-net timeout covers a real loss.
	bPending.store(false);
	if (!bSendFailureWarned.exchange(true))
	{
		UE_LOGF(LogGrpcNghttp2, Warning, "gRPC transport wake socket send failed; wakes fall back to the safety-net timeout until a send succeeds (further failures are not logged)");
	}
}

int32 FGrpcWakeSocket::Drain()
{
	int32 Total = 0;
	if (RecvSocket != nullptr)
	{
		uint8 Buffer[256];
		// Bounded: a misbehaving platform that keeps reporting zero-length successes must not hang the thread.
		for (int32 Attempt = 0; Attempt < 1024; ++Attempt)
		{
			int32 Read = 0;
			if (!RecvSocket->Recv(Buffer, sizeof(Buffer), Read, ESocketReceiveFlags::None) || Read <= 0)
			{
				break;
			}
			Total += Read;
		}
	}
	// Only after the reads (see the class comment).
	bPending.store(false);
	return Total;
}

bool FGrpcWakeSocket::ClearStalePending()
{
	// An RMW (not a plain store): when it reads the true written by a Notify, everything that notifier published
	// before its exchange is visible to this thread's following queue re-check.
	return bPending.exchange(false);
}

bool FGrpcWakeSocket::Reopen()
{
	if (GetSimulatedErrorForTesting() == ESimulatedError::Persistent)
	{
		return false;
	}
	TUniquePtr<FGrpcWakeSocket> Fresh = Create(Subsystem);
	if (!Fresh.IsValid())
	{
		return false;
	}
	{
		FScopeLock Lock(&SendLock);
		if (SendSocket == nullptr)
		{
			return false; // shut down meanwhile: Fresh closes its own sockets
		}
		Swap(SendSocket, Fresh->SendSocket);
	}
	Swap(RecvSocket, Fresh->RecvSocket);
	Swap(RecvAddr, Fresh->RecvAddr);
	// A wake sent to the old pair is gone. Clearing after the swap is safe: a Notify that still saw the flag set
	// published its work before, and the waiting thread re-checks its queues after this pass; a later Notify sends
	// to the new pair.
	bPending.store(false);
	SimulatedError.store((uint8)ESimulatedError::None);
	ReopenCount.fetch_add(1);
	return true; // Fresh now owns the old sockets and closes them
}

uint32 FGrpcWakeSocket::GetPendingBytesForTesting() const
{
	uint32 Size = 0;
	if (RecvSocket != nullptr && RecvSocket->HasPendingData(Size))
	{
		return Size;
	}
	return 0;
}
}
