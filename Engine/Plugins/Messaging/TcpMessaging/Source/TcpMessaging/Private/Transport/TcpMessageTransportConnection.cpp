// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Transport/TcpMessageTransportConnection.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "Serialization/ArrayWriter.h"
#include "Common/TcpSocketBuilder.h"
#include "Serialization/ArrayReader.h"
#include "TcpMessagingPrivate.h"
#include "TcpSerializedMessage.h"
#include "Transport/TcpDeserializedMessage.h"

/** How long after a send last failed with SE_ENOBUFS, once any retry has ended, a failing receive is held before the connection is lost. */
static constexpr double TcpMessagingBufferShortageGraceSeconds = 5.0;

/** Longest a connection may fail continuously while held for buffer shortages; a recovery in between starts the count afresh. */
static constexpr double TcpMessagingBufferShortageMaxHoldSeconds = 30.0;

/** A failure is re-checked for this long before it is acted on, so a send failing in the same instant has recorded its error. */
static constexpr double TcpMessagingFailureSettleSeconds = 0.1;

/** How often a send may fail with EWOULDBLOCK or EINTR right after the socket reported writable before the socket is treated as wedged. */
static constexpr uint32 TcpMessagingMaxWouldBlockRetries = 1000;

/** Longest a header or message write keeps trying with no byte accepted before the connection is lost; accepted bytes restart the count. */
static constexpr double TcpMessagingMaxSendStallSeconds = 30.0;

/** Most bytes handed to one socket send. Some platforms charge a whole in-flight send to the process's kernel memory, so one multi-megabyte
 *  send can exhaust it and fail unrelated allocations (UE-405751); splitting sends leaves the TCP stream unchanged on every platform. */
static constexpr int32 TcpMessagingMaxSendCallBytes = 64 * 1024;

/** Warnings for received messages that fail to deserialize, per connection; later drops log at Verbose so a peer cannot fill the log. */
static constexpr uint32 TcpMessagingMaxDropWarnings = 5;

/** Header sent over the connection as soon as it's opened */
struct FTcpMessageHeader
{
	uint32 MagicNumber;
	uint32 Version;
	FGuid NodeId;

	FTcpMessageHeader()
	:	MagicNumber(0)
	,	Version(0)
	{}

	FTcpMessageHeader(const FGuid& InNodeId)
	:	MagicNumber(TCP_MESSAGING_TRANSPORT_PROTOCOL_MAGIC)
	,	Version(ETcpMessagingVersion::LatestVersion)
	,	NodeId(InNodeId)
	{}

	bool IsValid() const
	{
		return
			MagicNumber == TCP_MESSAGING_TRANSPORT_PROTOCOL_MAGIC &&
			Version >= ETcpMessagingVersion::OldestSupportedVersion &&
			NodeId.IsValid();
	}

	FGuid GetNodeId() const
	{
		return NodeId;
	}

	uint32 GetVersion() const
	{
		return Version;
	}

	// Serializer
	friend FArchive& operator<<(FArchive& Ar, FTcpMessageHeader& H)
	{
		return Ar << H.MagicNumber << H.Version << H.NodeId;
	}
};


/* FTcpMessageTransportConnection structors
 *****************************************************************************/

FTcpMessageTransportConnection::FTcpMessageTransportConnection(FSocket* InSocket, const FIPv4Endpoint& InRemoteEndpoint, int32 InConnectionRetryDelay, int32 InConnectionRetryPeriod)
	: ConnectionState(STATE_Connecting)
	, OpenedTime(FDateTime::UtcNow())
	, RemoteEndpoint(InRemoteEndpoint)
	, LocalNodeId(FGuid::NewGuid())
	, bSentHeader(false)
	, bReceivedHeader(false)
	, bInboundStreamBroken(false)
	, SendLoss(ESendLoss::None)
	, LastBufferShortageTime(0.0)
	, bRetryingShortage(false)
	, RemoteProtocolVersion(0)
	, Socket(InSocket)
	, Thread(nullptr)
	, TotalBytesReceived(0)
	, DroppedMessageCount(0)
	, TotalBytesSent(0)
	, bRun(false)
	, ConnectionRetryDelay(InConnectionRetryDelay)
	, ConnectionRetryPeriod(InConnectionRetryPeriod)
	, RecvMessageDataRemaining(0)
{
	int32 NewSize = 0;
	Socket->SetReceiveBufferSize(TCP_MESSAGING_RECEIVE_BUFFER_SIZE, NewSize);
	Socket->SetSendBufferSize(TCP_MESSAGING_SEND_BUFFER_SIZE, NewSize);
}

FTcpMessageTransportConnection::~FTcpMessageTransportConnection()
{
	if (Thread != nullptr)
	{
		if(bRun)
		{
			bRun = false;
			Thread->WaitForCompletion();
		}
		delete Thread;
	}

	if (Socket)
	{
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
	}
}

/* FTcpMessageTransportConnection interface
 *****************************************************************************/

void FTcpMessageTransportConnection::Start()
{
	check(Thread == nullptr);
	bRun = true;
	Thread = FRunnableThread::Create(this, *FString::Printf(TEXT("FTcpMessageTransportConnection %s"), *RemoteEndpoint.ToString()), 128 * 1024, TPri_Normal);
}

bool FTcpMessageTransportConnection::Receive(TSharedPtr<FTcpDeserializedMessage, ESPMode::ThreadSafe>& OutMessage, FGuid& OutSenderNodeId)
{
	if(Inbox.Dequeue(OutMessage))
	{
		OutSenderNodeId = RemoteNodeId;
		return true;
	}
	return false;
}

bool FTcpMessageTransportConnection::Send(FTcpSerializedMessagePtr Message)
{
	FScopeLock SendLock(&SendCriticalSection);

	if (GetConnectionState() == STATE_Connected && bSentHeader)
	{
		const TArray<uint8>& Payload = Message->GetDataArray();

		// A connection the outgoing side has given up refuses every message until the connection thread rebuilds it (or, with no retry,
		// shuts it down for the peer to reconnect); callers see the same false as for any other failed send.
		if (SendLoss.load() != ESendLoss::None)
		{
			UE_LOGF(LogTcpMessaging, Verbose, "Refused a %d byte message to '%ls', the connection is being given up.",
				Payload.Num(), *RemoteEndpoint.ToString());
			return false;
		}

		// send the payload size
		FArrayWriter MessagesizeData = FArrayWriter(true);
		uint32 Messagesize = Payload.Num();
		MessagesizeData << Messagesize;

		// Four bytes get one attempt: a shortage here costs this message, not a retry budget held under the send lock.
		int32 PrefixBytesSent = 0;
		ESocketErrors SendError = SE_NO_ERROR;
		double PrefixProgressTime = FPlatformTime::Seconds();
		EBlockingSendResult Result = BlockingSend(MessagesizeData.GetData(), sizeof(uint32), PrefixBytesSent, SendError, PrefixProgressTime);
		if (Result != EBlockingSendResult::Sent)
		{
			RecordSendFailure(Result, PrefixBytesSent > 0);
			if (Result == EBlockingSendResult::Stopped)
			{
				UE_LOGF(LogTcpMessaging, Verbose, "Dropped a %d byte message to '%ls', the connection is stopping.",
					Payload.Num(), *RemoteEndpoint.ToString());
				return false;
			}
			UE_LOGF(LogTcpMessaging, Warning, "Dropped a %d byte message to '%ls', size prefix write failed after %d bytes: %ls.",
				Payload.Num(), *RemoteEndpoint.ToString(), PrefixBytesSent, *DescribeSendFailure(Result, SendError));
			return false;
		}

		TotalBytesSent += sizeof(uint32);

		// send the payload
		int32 PayloadBytesSent = 0;
		Result = ChunkedBlockingSend(Payload.GetData(), Payload.Num(), PayloadBytesSent, SendError);
		if (Result != EBlockingSendResult::Sent)
		{
			// The prefix is already out, so the stream is misframed however many payload bytes followed it.
			RecordSendFailure(Result, true);
			if (Result == EBlockingSendResult::Stopped)
			{
				UE_LOGF(LogTcpMessaging, Verbose, "Dropped a %d byte message to '%ls', the connection is stopping.",
					Payload.Num(), *RemoteEndpoint.ToString());
				return false;
			}
			UE_LOGF(LogTcpMessaging, Warning, "Dropped a %d byte message to '%ls' after %d payload bytes went out: %ls; "
				"closing the connection to restore framing.",
				Payload.Num(), *RemoteEndpoint.ToString(), PayloadBytesSent, *DescribeSendFailure(Result, SendError));
			return false;
		}

		TotalBytesSent += Payload.Num();

		return true;
	}

	return false;
}


/* FRunnable interface
 *****************************************************************************/

bool FTcpMessageTransportConnection::Init()
{
	return (Socket != nullptr);
}

uint32 FTcpMessageTransportConnection::Run()
{
	UE_LOGF(LogTcpMessaging, Log, "Started Connection to '%ls'", *RemoteEndpoint.ToString());

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TOptional<double> FailureStart;
	TOptional<double> HoldWarnedAt;
	bool bHeldThisFailure = false;

	while (bRun)
	{
		// Try sending the header if needed, and receiving messages, and detect if they failed or a send has given the connection up.
		// Once the header is out, inbound data is drained before a failed send is acted on, so messages that already arrived are kept.
		const bool bReceiveFailed = !SendHeader() || !ReceiveMessages();
		const ESendLoss Loss = SendLoss.load();
		// The socket's state probe is not asked: its poll fails on a buffer-starved socket while the peer is alive, and a real
		// socket error fails the next receive anyway.
		const bool bLostConnection = bReceiveFailed || Loss != ESendLoss::None;
		if (bLostConnection && bRun)
		{
			// A failed send is the only trustworthy sign of a socket buffer shortage (a failed receive looks the same as a closed socket),
			// so a failing connection is held while a sender retries one, and for a grace period after, instead of being given up.
			const double Now = FPlatformTime::Seconds();
			if (!FailureStart.IsSet())
			{
				FailureStart = Now;
			}
			const double Failing = Now - FailureStart.GetValue();
			const double LastShortage = LastBufferShortageTime.load();
			const bool bShortOfBuffers = bRetryingShortage.load()
				|| (LastShortage > 0.0 && Now - LastShortage < TcpMessagingBufferShortageGraceSeconds);
			const bool bSettling = Failing < TcpMessagingFailureSettleSeconds;
			const bool bWithinMaxHold = Failing < TcpMessagingBufferShortageMaxHoldSeconds;
			if (Loss == ESendLoss::None && !bInboundStreamBroken && ((bShortOfBuffers && bWithinMaxHold) || bSettling))
			{
				if (bShortOfBuffers)
				{
					bHeldThisFailure = true;
					// One Warning per grace window; the latch is time based and only reset when the connection is given up.
					if (!HoldWarnedAt.IsSet() || Now - HoldWarnedAt.GetValue() >= TcpMessagingBufferShortageGraceSeconds)
					{
						HoldWarnedAt = Now;
						UE_LOGF(LogTcpMessaging, Warning, "Connection to '%ls' failed while the socket is short of buffers (SE_ENOBUFS on send); "
							"holding it through the retry and for %.0f s past the last shortage, %.0f s of continuous failure at most.",
							*RemoteEndpoint.ToString(), TcpMessagingBufferShortageGraceSeconds, TcpMessagingBufferShortageMaxHoldSeconds);
					}
				}
				FPlatformProcess::SleepNoStats(0.05f);
				continue;
			}
			if (bHeldThisFailure && Loss == ESendLoss::None && !bInboundStreamBroken)
			{
				UE_LOGF(LogTcpMessaging, Warning, "Connection to '%ls' did not recover while held for buffer shortages (%.1f s), giving it up.",
					*RemoteEndpoint.ToString(), Failing);
			}
			FailureStart.Reset();
			HoldWarnedAt.Reset();
			bHeldThisFailure = false;

			// Losing an established connection costs every message in flight, so report why at a verbosity that reaches a normal log.
			// With no peer header yet, no message is in flight: the failure is a retry against an endpoint that is not up, or a bad header.
			const ESocketErrors LastError = SocketSubsystem->GetLastErrorCode(); // For the report only; a code read here may be stale.
			if (!bReceivedHeader && !bInboundStreamBroken)
			{
				UE_LOGF(LogTcpMessaging, Verbose, "Connection to '%ls' was not established, last socket error %ls (%d).",
					*RemoteEndpoint.ToString(), SocketSubsystem->GetSocketError(LastError), (int32)LastError);
			}
			else if (Loss == ESendLoss::StreamCutOff)
			{
				UE_LOGF(LogTcpMessaging, Warning, "Outgoing stream to '%ls' was cut off inside a header or message, "
					"closing the connection to restore framing.", *RemoteEndpoint.ToString());
			}
			else if (Loss == ESendLoss::SendFailed)
			{
				UE_LOGF(LogTcpMessaging, Warning, "A send to '%ls' failed or stalled, closing the connection.", *RemoteEndpoint.ToString());
			}
			else if (bInboundStreamBroken)
			{
				UE_LOGF(LogTcpMessaging, Warning, "Inbound stream from '%ls' stopped parsing, closing the connection.", *RemoteEndpoint.ToString());
			}
			else
			{
				UE_LOGF(LogTcpMessaging, Warning, "Lost connection to '%ls' after %llu bytes received, last socket error %ls (%d).",
					*RemoteEndpoint.ToString(), TotalBytesReceived, SocketSubsystem->GetSocketError(LastError), (int32)LastError);
			}

			// Disconnected. Reconnect if requested.
			const float Delay = ConnectionRetryDelay;
			if (Delay > 0)
			{
				bool bReconnectPending = false;
				{
				    // Wait for any sending before we close the socket
				    FScopeLock SendLock(&SendCriticalSection);
    
				    Socket->Close();
				    ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
					Socket = nullptr;

					for (float TimeSpentRetrying = 0; bRun && Socket == nullptr && TimeSpentRetrying <= ConnectionRetryPeriod; TimeSpentRetrying += Delay)
					{
						UE_LOGF(LogTcpMessaging, Verbose, "Connection to '%ls' failed, retrying...", *RemoteEndpoint.ToString());
						FPlatformProcess::Sleep(ConnectionRetryDelay);

						Socket = FTcpSocketBuilder(TEXT("FTcpMessageTransport.RemoteConnection"))
							.WithSendBufferSize(TCP_MESSAGING_SEND_BUFFER_SIZE)
							.WithReceiveBufferSize(TCP_MESSAGING_RECEIVE_BUFFER_SIZE);

						if (Socket && Socket->Connect(RemoteEndpoint.ToInternetAddr().Get()))
						{
							bSentHeader = false;
							bReceivedHeader = false;
							SendLoss = ESendLoss::None;
							bInboundStreamBroken = false;
							// A new stream starts with no partial message in either direction and no memory of the old socket's shortage.
							LastBufferShortageTime = 0.0;
							RecvMessageDataRemaining = 0;
							RecvMessageData.Reset();
							DroppedMessageCount = 0;
							ConnectionState = STATE_DisconnectReconnectPending;
							RemoteNodeId.Invalidate();
							bReconnectPending = true;
						}
						else
						{
							if (Socket)
							{
								ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
								Socket = nullptr;
								bRun = false;
							}
						}
					}

					if (Socket == nullptr)
					{
						// Nothing to run on: end the thread, and keep senders off the null socket until it has reported Disconnected.
						bSentHeader = false;
						bRun = false;
					}
				}

				if (bReconnectPending)
				{
					ConnectionStateChangedDelegate.ExecuteIfBound();
				}
				else
				{
					UE_LOGF(LogTcpMessaging, Error, "Reconnection to '%ls' failed.", *RemoteEndpoint.ToString());
				}
			}
			else
			{
				bRun = false;
			}
		}
		else if (!bLostConnection && FailureStart.IsSet())
		{
			// Only a hold that outlasted the settle window earns a recovery line; shorter flaps and failures never held stay silent.
			const double Failed = FPlatformTime::Seconds() - FailureStart.GetValue();
			if (bHeldThisFailure && Failed >= TcpMessagingFailureSettleSeconds)
			{
				UE_LOGF(LogTcpMessaging, Log, "Connection to '%ls' recovered after failing for %.2f s.", *RemoteEndpoint.ToString(), Failed);
			}
			FailureStart.Reset();
			bHeldThisFailure = false;
		}

		FPlatformProcess::SleepNoStats(0.0001f);
	}

	{
		FScopeLock SendLock(&SendCriticalSection);
		// Closed here rather than at destruction, which waits for the last reference (the node map holds one until a message is next
		// transported): the peer sees the disconnect at once and reconnects instead of waiting on a stream given up inside a message.
		if (Socket)
		{
			Socket->Close();
		}
		ConnectionState = STATE_Disconnected;
	}
	ConnectionStateChangedDelegate.ExecuteIfBound();
	
	RemoteNodeId.Invalidate();
	ClosedTime = FDateTime::UtcNow();

	// Clear the delegate to remove a reference to this connection
	ConnectionStateChangedDelegate.Unbind();
	return 0;
}

void FTcpMessageTransportConnection::Stop()
{
	if (Socket)
	{
		Socket->Close();
	}
}

void FTcpMessageTransportConnection::Exit()
{
	// do nothing
}


/* FTcpMessageTransportConnection implementation
 *****************************************************************************/

void FTcpMessageTransportConnection::Close()
{
	// let the thread shutdown on its own
	if (Thread != nullptr)
	{
		bRun = false;
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
	}

	// if there a socket, close it so our peer will get a quick disconnect notification
	if (Socket)
	{
		Socket->Close();
	}
}

uint64 FTcpMessageTransportConnection::GetTotalBytesReceived() const
{
	return TotalBytesReceived;
}

uint64 FTcpMessageTransportConnection::GetTotalBytesSent() const
{
	return TotalBytesSent;
}

FText FTcpMessageTransportConnection::GetName() const
{
	return RemoteEndpoint.ToText();
}

FTimespan FTcpMessageTransportConnection::GetUptime() const
{
	if (ConnectionState == STATE_Connected)
	{
		return (FDateTime::UtcNow() - OpenedTime);
	}

	return (ClosedTime - OpenedTime);
}

FTcpMessageTransportConnection::EConnectionState FTcpMessageTransportConnection::GetConnectionState() const
{
	return ConnectionState;
}

FGuid FTcpMessageTransportConnection::GetRemoteNodeId() const
{
	return RemoteNodeId;
}

bool FTcpMessageTransportConnection::ReceiveMessages()
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	uint32 PendingDataSize = 0;

	auto GetReadableErrorCode = [SocketSubsystem]() -> FString
	{
		ESocketErrors LastError = SocketSubsystem->GetLastErrorCode();
		return FString::Printf(TEXT("%s (%d)"), SocketSubsystem->GetSocketError(LastError), (int32)LastError);
	};

	// check if the socket has closed
	{
		int32 BytesRead;
		uint8 Dummy;
		if (!Socket->Recv(&Dummy, 1, BytesRead, ESocketReceiveFlags::Peek))
		{
			UE_LOGF(LogTcpMessaging, Verbose, "Dummy read failed with code %ls", *GetReadableErrorCode());
			return false;
		}
	}

	// Block waiting for some data; an idle second is not a failure, the peek above is what reports a closed or failed socket.
	if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1.0)))
	{
		// The wait returns at once when the socket cannot be polled, so pace the retry.
		FPlatformProcess::SleepNoStats(0.05f);
		return true;
	}

	if (!bReceivedHeader)
	{
		if (Socket->HasPendingData(PendingDataSize) && PendingDataSize >= sizeof(FTcpMessageHeader))
		{
			FArrayReader HeaderData = FArrayReader(true);
			HeaderData.SetNumUninitialized(sizeof(FTcpMessageHeader));
			int32 BytesRead = 0;
			if (!Socket->Recv(HeaderData.GetData(), sizeof(FTcpMessageHeader), BytesRead))
			{
				UE_LOGF(LogTcpMessaging, Verbose, "Header read failed with code %ls", *GetReadableErrorCode());
				return false;
			}

			check(BytesRead == sizeof(FTcpMessageHeader));
			TotalBytesReceived += BytesRead;

			FTcpMessageHeader MessageHeader;
			HeaderData << MessageHeader;

			if (!MessageHeader.IsValid())
			{
				UE_LOGF(LogTcpMessaging, Verbose, "Header read failed with invalid header");
				bInboundStreamBroken = true;
				return false;
			}
			else
			{
				RemoteNodeId = MessageHeader.GetNodeId();
				RemoteProtocolVersion = MessageHeader.GetVersion();
				bReceivedHeader = true;
				OpenedTime = FDateTime::UtcNow();
				{
					FScopeLock SendLock(&SendCriticalSection);
					ConnectionState = STATE_Connected;
				}
				ConnectionStateChangedDelegate.ExecuteIfBound();
			}
		}
		else
		{
			// no header yet
			return true;
		}
	}

	// keep going until we have no data.
	for(;;)
	{
		int32 BytesRead = 0;
		// See if we're in the process of receiving a (large) message
		if (RecvMessageDataRemaining == 0)
		{
			// no partial message. Try to receive the size of a message
			if (!Socket->HasPendingData(PendingDataSize) || (PendingDataSize < sizeof(uint32)))
			{
				// no messages
				return true;
			}

			FArrayReader MessagesizeData = FArrayReader(true);
			MessagesizeData.SetNumUninitialized(sizeof(uint32));

			// read message size from the stream
			BytesRead = 0;
			if (!Socket->Recv(MessagesizeData.GetData(), sizeof(uint32), BytesRead))
			{
				UE_LOGF(LogTcpMessaging, Verbose, "In progress read failed with code %ls", *GetReadableErrorCode());
				return false;
			}

			check(BytesRead == sizeof(uint32));
			TotalBytesReceived += BytesRead;

			// Setup variables to receive the message
			MessagesizeData << RecvMessageDataRemaining;

			if (RecvMessageDataRemaining <= 0)
			{
				UE_LOGF(LogTcpMessaging, Error, "Read failed due to invalid Message Size: %d", RecvMessageDataRemaining);
				// Leave no partial-message state behind; the stream is misframed and the connection is given up
				// (rebuilt, or closed for the peer to reconnect).
				RecvMessageDataRemaining = 0;
				bInboundStreamBroken = true;
				return false;
			}

			RecvMessageData = MakeShareable(new FArrayReader(true));
			RecvMessageData->SetNumUninitialized(RecvMessageDataRemaining);
		}

		BytesRead = 0;
		if (!Socket->Recv(RecvMessageData->GetData() + RecvMessageData->Num() - RecvMessageDataRemaining, RecvMessageDataRemaining, BytesRead))
		{
			UE_LOGF(LogTcpMessaging, Verbose, "Read failed with code %ls", *GetReadableErrorCode());
			return false;
		}

		if (BytesRead > 0)
		{
			check(BytesRead <= RecvMessageDataRemaining);
			TotalBytesReceived += BytesRead;
			RecvMessageDataRemaining -= BytesRead;
			if (RecvMessageDataRemaining == 0)
			{
				TSharedPtr<FTcpDeserializedMessage, ESPMode::ThreadSafe> DeserializedMessage = MakeShareable(new FTcpDeserializedMessage(nullptr, RemoteEndpoint.Address.IsLoopbackAddress()));
				if (DeserializedMessage->Deserialize(RecvMessageData))
				{
					Inbox.Enqueue(DeserializedMessage);
				}
				else if (DeserializedMessage->IsUnknownType())
				{
					// A type this process has no struct for is routine on a shared bus and says nothing about the stream: Verbose, as before, and
					// not counted against the cap below.
					UE_LOGF(LogTcpMessaging, Verbose, "Dropped a %d byte message from '%ls': %ls.",
						RecvMessageData->Num(), *RemoteEndpoint.ToString(), *DeserializedMessage->GetDeserializeFailure());
				}
				else
				{
					// Framing comes from the size prefix, so only this message is lost; nothing else reports it. After TcpMessagingMaxDropWarnings
					// the line falls to Verbose so a peer sending junk cannot fill the log.
					DroppedMessageCount += DroppedMessageCount < MAX_uint32 ? 1 : 0;
					if (DroppedMessageCount <= TcpMessagingMaxDropWarnings)
					{
						UE_LOGF(LogTcpMessaging, Warning, "Dropped a %d byte message from '%ls', %u so far on this connection: %ls.",
							RecvMessageData->Num(), *RemoteEndpoint.ToString(), DroppedMessageCount, *DeserializedMessage->GetDeserializeFailure());
					}
					else
					{
						UE_LOGF(LogTcpMessaging, Verbose, "Dropped a %d byte message from '%ls', %u so far on this connection: %ls.",
							RecvMessageData->Num(), *RemoteEndpoint.ToString(), DroppedMessageCount, *DeserializedMessage->GetDeserializeFailure());
					}
				}
				RecvMessageData.Reset();
			}
		}
		else
		{
			// no data
			return true;
		}
	}
}

FTcpMessageTransportConnection::EBlockingSendResult FTcpMessageTransportConnection::ChunkedBlockingSend(
	const uint8* Data, int32 Count, int32& OutBytesSent, ESocketErrors& OutSendError)
{
	// One stall budget covers the whole write, so a shortage after a long run of unaccepted sends does not start it over.
	double LastProgressTime = FPlatformTime::Seconds();
	EBlockingSendResult Result = BlockingSend(Data, Count, OutBytesSent, OutSendError, LastProgressTime);
	if (Result != EBlockingSendResult::ShortOfBuffers)
	{
		return Result;
	}
	// A shortage met once the stall budget has already passed without an accepted byte is not retried.
	if (FPlatformTime::Seconds() - LastProgressTime >= TcpMessagingMaxSendStallSeconds)
	{
		return EBlockingSendResult::Stalled;
	}

	const uint32 MaxRetries = 16;
	uint32 NumRetries = 0;

	// The shortage lasts for as long as this retry does, and the connection thread holds a failing receive meanwhile.
	bRetryingShortage = true;
	ON_SCOPE_EXIT { bRetryingShortage = false; };

	UE_LOGF(LogTcpMessaging, Log, "Could not send %d bytes to '%ls' in one send, %d were accepted; "
		"retrying the rest after a pause, in pieces of at most %d KB.", Count, *RemoteEndpoint.ToString(), OutBytesSent, TcpMessagingMaxSendCallBytes / 1024);
	FPlatformProcess::Sleep(1);
	// A connection that is stopping must not keep a sender waiting on it.
	if (!bRun)
	{
		return EBlockingSendResult::Stopped;
	}
	// Resume after the bytes the socket already accepted; restarting from byte zero would corrupt the peer's framing.
	const uint8* Buf = Data + OutBytesSent;
	int32 BufSz = Count - OutBytesSent;
	while (BufSz > 0)
	{
		int SendMax = FMath::Min(BufSz, TcpMessagingMaxSendCallBytes);
		int32 ChunkBytesSent = 0;
		ESocketErrors ChunkError = SE_NO_ERROR;
		Result = BlockingSend(Buf, SendMax, ChunkBytesSent, ChunkError, LastProgressTime);
		if (ChunkError != SE_NO_ERROR)
		{
			OutSendError = ChunkError;
		}
		Buf += ChunkBytesSent;
		BufSz -= ChunkBytesSent;
		OutBytesSent += ChunkBytesSent;
		if (Result != EBlockingSendResult::Sent)
		{
			// Keep waiting only while the socket itself keeps reporting a shortage; any other failure means the connection is gone.
			if (Result != EBlockingSendResult::ShortOfBuffers)
			{
				return Result;
			}
			if (NumRetries >= MaxRetries)
			{
				return EBlockingSendResult::ShortageExhausted;
			}
			if (FPlatformTime::Seconds() - LastProgressTime >= TcpMessagingMaxSendStallSeconds)
			{
				return EBlockingSendResult::Stalled;
			}
			FPlatformProcess::Sleep(1);
			if (!bRun)
			{
				return EBlockingSendResult::Stopped;
			}
			NumRetries++;
			UE_LOGF(LogTcpMessaging, Verbose, "%d retries sending small chunks", NumRetries);
		}
	}

	return EBlockingSendResult::Sent;
}

FTcpMessageTransportConnection::EBlockingSendResult FTcpMessageTransportConnection::BlockingSend(
	const uint8* Data, int32 BytesToSend, int32& OutBytesSent, ESocketErrors& OutSendError, double& InOutLastProgressTime)
{
	OutBytesSent = 0;
	OutSendError = SE_NO_ERROR;
	uint32 WouldBlockRetries = 0;
	while (BytesToSend > 0)
	{
		// The send is tried whether or not the socket reports writable: the report fails on a buffer-starved socket, and only the
		// send call itself shows a reset or closed peer, which a writability wait never does.
		const bool bReportedWritable = Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromSeconds(1.0));
		// A connection that is stopping must not keep a sender waiting on it.
		if (!bRun)
		{
			return EBlockingSendResult::Stopped;
		}

		int32 BytesSent = 0;
		if (!Socket->Send(Data, FMath::Min(BytesToSend, TcpMessagingMaxSendCallBytes), BytesSent))
		{
			// FSocket::Send fails only when the send call itself failed, so the error code read here on the same thread belongs to this call.
			const ESocketErrors SendError = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLastErrorCode();
			if (SendError == SE_EWOULDBLOCK || SendError == SE_EINTR)
			{
				// Nothing was accepted: past the stall budget since the last accepted byte, the write is given up whatever the wait reported.
				if (FPlatformTime::Seconds() - InOutLastProgressTime >= TcpMessagingMaxSendStallSeconds)
				{
					OutSendError = SendError;
					return EBlockingSendResult::Stalled;
				}
				if (!bReportedWritable)
				{
					// Not writable, as reported or unreported: wait again, paced in case the wait returns at once.
					FPlatformProcess::SleepNoStats(0.05f);
					continue;
				}
				if (++WouldBlockRetries <= TcpMessagingMaxWouldBlockRetries)
				{
					// The socket filled up or the call was interrupted between the writability wait and the send; back off and wait again.
					FPlatformProcess::SleepNoStats(0.001f);
					continue;
				}
			}
			OutSendError = SendError;
			if (SendError == SE_ENOBUFS)
			{
				LastBufferShortageTime = FPlatformTime::Seconds();
				return EBlockingSendResult::ShortOfBuffers;
			}
			return EBlockingSendResult::SendFailed;
		}
		BytesToSend -= BytesSent;
		Data += BytesSent;
		OutBytesSent += BytesSent;
		WouldBlockRetries = 0;
		InOutLastProgressTime = FPlatformTime::Seconds();
	}
	return EBlockingSendResult::Sent;
}

bool FTcpMessageTransportConnection::SendHeader()
{
	if (bSentHeader)
	{
		return true;
	}

	FScopeLock SendLock(&SendCriticalSection);

	// See if we're writable
	if (!Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromSeconds(5)))
	{
		return true;
	}

	FArrayWriter HeaderData;
	FTcpMessageHeader MessageHeader(LocalNodeId);
	HeaderData << MessageHeader;

	int32 HeaderBytesSent = 0;
	ESocketErrors SendError = SE_NO_ERROR;
	double HeaderProgressTime = FPlatformTime::Seconds();
	const EBlockingSendResult Result = BlockingSend(HeaderData.GetData(), sizeof(FTcpMessageHeader), HeaderBytesSent, SendError, HeaderProgressTime);
	if (Result != EBlockingSendResult::Sent)
	{
		// A partly written header leaves the peer misframed and needs a new stream; a header that failed for lack of buffers is sent
		// again on the next pass while the connection is held.
		RecordSendFailure(Result, HeaderBytesSent > 0);
		if (Result == EBlockingSendResult::Stopped)
		{
			return false;
		}
		if (Result == EBlockingSendResult::ShortOfBuffers && HeaderBytesSent == 0)
		{
			UE_LOGF(LogTcpMessaging, Verbose, "Header write to '%ls' found no socket buffers, retrying while the connection is held.",
				*RemoteEndpoint.ToString());
		}
		else
		{
			// Header traffic precedes the handshake, so Run() reports the loss and the detail stays at Verbose.
			UE_LOGF(LogTcpMessaging, Verbose, "Header write to '%ls' failed after %d bytes: %ls.",
				*RemoteEndpoint.ToString(), HeaderBytesSent, *DescribeSendFailure(Result, SendError));
		}
		return false;
	}

	bSentHeader = true;
	TotalBytesSent += sizeof(FTcpMessageHeader);

	return true;
}

void FTcpMessageTransportConnection::RecordSendFailure(EBlockingSendResult Result, bool bStreamCutOff)
{
	// Called under SendCriticalSection.
	if (bStreamCutOff)
	{
		SendLoss = ESendLoss::StreamCutOff;
	}
	else if (Result == EBlockingSendResult::SendFailed || Result == EBlockingSendResult::Stalled || Result == EBlockingSendResult::ShortageExhausted)
	{
		SendLoss = ESendLoss::SendFailed;
	}
}

FString FTcpMessageTransportConnection::DescribeSendFailure(EBlockingSendResult Result, ESocketErrors SendError)
{
	if (Result == EBlockingSendResult::Stalled)
	{
		return FString::Printf(TEXT("no bytes were accepted for at least %.0f s, last socket error %s (%d)"),
			TcpMessagingMaxSendStallSeconds, ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetSocketError(SendError), (int32)SendError);
	}
	if (Result == EBlockingSendResult::Stopped)
	{
		return TEXT("the connection is stopping");
	}
	if (Result == EBlockingSendResult::ShortageExhausted)
	{
		return TEXT("the socket stayed short of buffers (SE_ENOBUFS) for the whole retry budget");
	}
	return FString::Printf(TEXT("socket error %s (%d)"),
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetSocketError(SendError), (int32)SendError);
}

