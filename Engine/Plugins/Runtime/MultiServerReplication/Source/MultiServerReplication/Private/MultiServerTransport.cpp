// Copyright Epic Games, Inc. All Rights Reserved.

#include "MultiServerTransport.h"
#include "Misc/SecureHash.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryReader.h"
#include "UObject/RemoteObjectTransfer.h"
#include "Engine/EngineBaseTypes.h"
#include "ProfilingDebugging/CsvProfiler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MultiServerTransport)

CSV_DEFINE_CATEGORY(MultiServerTransport, true); 
DEFINE_LOG_CATEGORY_STATIC(LogMultiServerTransport, Log, All);

class FMultiServerTransportWriter : public FMemoryWriter
{
public:
	FMultiServerTransportWriter(TArray<uint8>& InBytes)
		: FMemoryWriter(InBytes)
	{
		SetUseUnversionedPropertySerialization(true);
		SetPortFlags(PPF_AvoidRemoteObjectMigration);
		ArNoDelta = true;
	}

	using FMemoryWriter::operator<<;

	virtual FArchive& operator<<(UObject*& Obj) override
	{
		FRemoteObjectReference RemoteReference { FObjectPtr(Obj) };
		RemoteReference.Serialize(*this);
		return *this;
	}

	virtual FArchive& operator<<(FObjectPtr& Value) override 
	{
		FRemoteObjectReference RemoteReference(Value);
		RemoteReference.Serialize(*this);
		return *this;
	}

	virtual FArchive& operator<<(FWeakObjectPtr& Value) override
	{
		FRemoteObjectReference RemoteReference(Value);
		RemoteReference.Serialize(*this);
		return *this;
	}

	virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FSoftObjectPath& Value) override { return FArchiveUObject::SerializeSoftObjectPath(*this, Value); }
};

class FMultiServerTransportReader : public FMemoryReader
{
public:
	FMultiServerTransportReader(TArray<uint8>& InBytes)
		: FMemoryReader(InBytes)
	{
		SetUseUnversionedPropertySerialization(true);
		SetPortFlags(PPF_AvoidRemoteObjectMigration);
		ArNoDelta = true;
	}

	using FMemoryReader::operator<<;

	virtual FArchive& operator<<(UObject*& Obj) override
	{
		FRemoteObjectReference RemoteReference;
		RemoteReference.Serialize(*this);
		Obj = RemoteReference.Resolve();
		return *this;
	}

	virtual FArchive& operator<<(FObjectPtr& Value) override 
	{
		FRemoteObjectReference RemoteReference;
		RemoteReference.Serialize(*this);
		Value = RemoteReference.ToObjectPtr();
		return *this;
	}

	virtual FArchive& operator<<(FWeakObjectPtr& Value) override
	{
		FRemoteObjectReference RemoteReference;
		RemoteReference.Serialize(*this);
		Value = RemoteReference.ToWeakPtr();
		return *this;
	}

	virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FSoftObjectPath& Value) override { return FArchiveUObject::SerializeSoftObjectPath(*this, Value); }
};

FMultiServerTransport::FMultiServerTransport(
	const FString& SharedSessionKeySecretString,
	const FString& InLocalPeerId,
	uint16 ListenPort,
	const FString& LocalServerAddress,
	const TArray<FString>& InAllServerAddresses,
	TSubclassOf<UMultiServerTransportEndpoint> EndpointClass) :
		AllServerAddresses(InAllServerAddresses),
		LocalPeerId(InLocalPeerId)
{
	UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport initializing...");

	UE_LOGF(LogMultiServerTransport, Log, "FMultiServerTransport local address: %ls", *LocalServerAddress);
	for (int32 Index = 0; Index < InAllServerAddresses.Num(); Index++)
	{
		const FString& Address = InAllServerAddresses[Index];
		UE_LOGF(LogMultiServerTransport, Log, "FMultiServerTransport peer %d address: %ls", Index, *Address);
	}

	// store the session key bytes
	for (int i = 0; i < SharedSessionKeySize; i++)
	{
		uint8 Byte = 0;

		if (i < SharedSessionKeySecretString.Len())
		{
			Byte = static_cast<uint8>(SharedSessionKeySecretString[i]);
		}

		SharedSessionKeySecret[i] = Byte;
	}

	// Assume every server will receive the same list of addresses.
	// Sort it so all servers can deterministically figure out who else they need to connect to.
	Algo::Sort(AllServerAddresses);

	// calculate our peer index:
	LocalPeerIndex = AllServerAddresses.IndexOfByPredicate([&LocalServerAddress, ListenPort](const FString& PeerAddress)
	{
		FURL PeerURL(nullptr, ToCStr(PeerAddress), ETravelType::TRAVEL_Absolute);
		return PeerURL.Host.Equals(LocalServerAddress) && PeerURL.Port == ListenPort;
	});

	check(0 <= LocalPeerIndex && LocalPeerIndex < AllServerAddresses.Num());

	UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport: LocalPeerIndex is %d", LocalPeerIndex);

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	check(SocketSubsystem->IsSocketWaitSupported());

	for (FString& PeerAddress : AllServerAddresses)
	{
		FURL PeerURL(nullptr, ToCStr(PeerAddress), ETravelType::TRAVEL_Absolute);
		if (PeerURL.Host.Equals(LocalServerAddress))
		{
			const FString LoopbackAddress = FString::Printf(TEXT("127.0.0.1:%d"), PeerURL.Port);
			UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport: peer address %ls is on this machine, using %ls instead", *PeerAddress, *LoopbackAddress);
			PeerAddress = LoopbackAddress;
		}
	}

	TSharedRef<FInternetAddr> ListenAddress = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	ListenAddress->SetAnyAddress();
	ListenAddress->SetPort(ListenPort);

	ListenSocket = SocketSubsystem->CreateUniqueSocket(TEXT("Stream"), TEXT("FMultiServerTransport Listener"), false);
	ListenSocket->SetNoDelay(true);
	ListenSocket->Bind(*ListenAddress);

	// ensure the listen backlog is big enough, otherwise the socket thread entrypoint will deadlock
	// as we Connect() to each other peer in a blocking loop before we get on to the business
	// of calling Accept() for incoming connections
	ListenSocket->Listen(AllServerAddresses.Num());

	// hook up the loopback send/recv signal sockets
	{
		TSharedRef<FInternetAddr> EphemeralLoopbackAddress = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		EphemeralLoopbackAddress->SetLoopbackAddress();
		EphemeralLoopbackAddress->SetPort(0);

		FUniqueSocket LoopbackListenSocket = SocketSubsystem->CreateUniqueSocket(TEXT("Stream"), TEXT("FMultiServerTransport LoopbackListener"), false);
		LoopbackListenSocket->SetNoDelay(true);
		LoopbackListenSocket->Bind(*EphemeralLoopbackAddress);
		LoopbackListenSocket->Listen(1);

		// get back the actual address we bound to
		LoopbackListenSocket->GetAddress(*EphemeralLoopbackAddress);

		LoopbackSendSocket = SocketSubsystem->CreateUniqueSocket(TEXT("Stream"), TEXT("FMultiServerTransport LoopbackSend"), false);
		LoopbackSendSocket->SetNoDelay(true);
		LoopbackSendSocket->Connect(*EphemeralLoopbackAddress);

		LoopbackRecvSocket = FUniqueSocket(LoopbackListenSocket->Accept(TEXT("FMultiServerTransport LoopbackRecv")));
	}

	// launch the thread
	bIsRunning = true;
	TransportThread = TUniquePtr<FRunnableThread>(FRunnableThread::Create(this, TEXT("FMultiServerTransport thread")));

	// now that the thread is running and connections are being established, we wait for it all to complete:
	{
		// first, block on all servers connecting
		UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport initial waiting for all server connections...");
		while (!AllEndpointsConnectedEventQueue.Dequeue().IsSet())
		{
			FPlatformProcess::Sleep(0.1f);
		}
		UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport all %d servers connected!", ConnectedEndpointCount);

		// now we're good to go!
	}

	// create all of the RPC endpoints before returning
	{
		// (this is expected to execute on the game thread, but in test harnesses we may 
		// be in a helper thread, so we need the FGCScopeGuard)
		FGCScopeGuard Guard;
		
		for (int32 PeerIndex = 0; PeerIndex < PeerStates.Num(); PeerIndex++)
		{
			TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];
			PeerState->Endpoint = NewObject<UMultiServerTransportEndpoint>(GetTransientPackage(), EndpointClass);
			PeerState->Endpoint->Transport = this;
			PeerState->Endpoint->PeerIndex = PeerIndex;
		}
	}
}

FMultiServerTransport::~FMultiServerTransport()
{
	Stop();
}

void FMultiServerTransport::CreatePendingPeerState(FUniqueSocket&& PeerSocket)
{
	UE_LOGF(LogMultiServerTransport, Verbose, "FMultiServerTransport: Creating pending peer state...");

	TUniquePtr<FPendingPeer>& NewPendingPeerState = PendingPeerStates.Emplace_GetRef(MakeUnique<FPendingPeer>());
	NewPendingPeerState->CreationTimeSeconds = FPlatformTime::Seconds();
	NewPendingPeerState->Socket = MoveTemp(PeerSocket);
}

void FMultiServerTransport::CreatePeerState(FUniqueSocket&& PeerSocket, const uint8* AuthMessageBytes, uint32 AuthMessageBytesSize)
{
	int32 PeerIndex = PeerStates.Num();

	TUniquePtr<FPeer>& NewPeerState = PeerStates.Emplace_GetRef(MakeUnique<FPeer>());
	NewPeerState->Socket = MoveTemp(PeerSocket);
	NewPeerState->SendStagingBuffer = MakeUnique<uint8[]>(FPeer::SendStagingBufferSize);
	NewPeerState->RecvStagingBuffer = MakeUnique<uint8[]>(FPeer::RecvStagingBufferSize);

#if CSV_PROFILER_STATS
	const FString CsvCategoryName = FString::Printf(TEXT("MultiServerTransportPeer-%d"), PeerIndex);
	int32 CsvCategoryIndex = FCsvProfiler::GetCategoryIndex(CsvCategoryName);
	if (CsvCategoryIndex == -1)
	{
		FCsvProfiler::RegisterCategory(CsvCategoryName, true, false);
		CsvCategoryIndex = FCsvProfiler::GetCategoryIndex(CsvCategoryName);
	}

	ensure(CsvCategoryIndex != -1);
	NewPeerState->CsvCategoryIndex = CsvCategoryIndex;
#endif

	if (AuthMessageBytes)
	{
		// if we are the side doing the connecting, we are responsible for sending up the
		// magic number and the Auth block, so just stuff those directly into the staging buffer
		FMemory::Memcpy(NewPeerState->SendStagingBuffer.Get(), &MagicNumber, 4);
		NewPeerState->SendStagingBufferPutIndex += 4;

		FMemory::Memcpy(NewPeerState->SendStagingBuffer.Get() + NewPeerState->SendStagingBufferPutIndex, AuthMessageBytes, AuthMessageBytesSize);
		NewPeerState->SendStagingBufferPutIndex += AuthMessageBytesSize;
	}

	// send the higher level handshake message to the other end as the first message
	// which will have the other end consider us as fully 'connected'
	NewPeerState->SendHandshakeMessage(LocalPeerId);
}

void FMultiServerTransport::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (TUniquePtr<FPeer>& PeerState : PeerStates)
	{
		Collector.AddReferencedObject(PeerState->Endpoint);
	}
}

FString FMultiServerTransport::GetReferencerName() const
{
	return TEXT("FMultiServerTransport");
}

static void CopyMemoryIntoSplitBuffer(uint8* DestBuffer, uint32 DestBufferSize, uint32 PutOffset, const void* SourceBuffer, uint32 SourceSize)
{
	uint32 ToCopyFirstChunkSize = 0;
	uint32 ToCopySecondChunkSize = 0;

	if ((PutOffset + SourceSize) <= DestBufferSize)
	{
		ToCopyFirstChunkSize = SourceSize;
		ToCopySecondChunkSize = 0;
	}
	else
	{
		ToCopyFirstChunkSize = DestBufferSize - PutOffset;
		ToCopySecondChunkSize = SourceSize - ToCopyFirstChunkSize;
	}

	FMemory::Memcpy(DestBuffer + PutOffset, SourceBuffer, ToCopyFirstChunkSize);

	if (ToCopySecondChunkSize > 0)
	{
		FMemory::Memcpy(DestBuffer, (const uint8*)SourceBuffer + ToCopyFirstChunkSize, ToCopySecondChunkSize);
	}
}

static void CopyMemoryFromSplitBuffer(void* DestBuffer, const uint8* SrcBuffer, uint32 SrcBufferSize, uint32 GetOffset, uint32 CopySize)
{
	uint32 ToCopyFirstChunkSize = 0;
	uint32 ToCopySecondChunkSize = 0;

	if ((GetOffset + CopySize) <= SrcBufferSize)
	{
		ToCopyFirstChunkSize = CopySize;
		ToCopySecondChunkSize = 0;
	}
	else
	{
		ToCopyFirstChunkSize = SrcBufferSize - GetOffset;
		ToCopySecondChunkSize = CopySize - ToCopyFirstChunkSize;
	}

	FMemory::Memcpy(DestBuffer, SrcBuffer + GetOffset, ToCopyFirstChunkSize);

	if (ToCopySecondChunkSize > 0)
	{
		FMemory::Memcpy((uint8*)DestBuffer + ToCopyFirstChunkSize, SrcBuffer, ToCopySecondChunkSize);
	}
}

uint32 FMultiServerTransport::FPeer::FMessageHeader::Deserialize(uint8* Buffer, const uint32 BufferSize, uint32& BufferGetIndex)
{
	CopyMemoryFromSplitBuffer(&Type, Buffer, BufferSize, BufferGetIndex, sizeof(Type));
	BufferGetIndex = (BufferGetIndex + sizeof(Type)) % BufferSize;

	CopyMemoryFromSplitBuffer(&Size, Buffer, BufferSize, BufferGetIndex, sizeof(Size));
	BufferGetIndex = (BufferGetIndex + sizeof(Size)) % BufferSize;

	return sizeof(Type) + sizeof(Size);
}

uint32 FMultiServerTransport::FPeer::FMessageHeader::Serialize(uint8* Buffer, uint32 BufferSize, uint32& BufferPutIndex)
{
	CopyMemoryIntoSplitBuffer(Buffer, BufferSize, BufferPutIndex, &Type, sizeof(Type));
	BufferPutIndex = (BufferPutIndex + sizeof(Type)) % BufferSize;

	CopyMemoryIntoSplitBuffer(Buffer, BufferSize, BufferPutIndex, &Size, sizeof(Size));
	BufferPutIndex = (BufferPutIndex + sizeof(Size)) % BufferSize;

	return sizeof(Type) + sizeof(Size);
}

void FMultiServerTransport::InitiateOutboundConnections()
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	// intiate blocking Connects to every other server

	// Balance the number of client vs. server connections to minimize latency when iterating & processing each peer.

	// Rules, where n is the total number of peers:
	// If the number of peers is even:
	//  -The first half of peers in AllServerAddresses connect to ceil((n - 1) / 2) other servers.
	//  -The second half of peers in AllServerAddresses connect to floor((n - 1) / 2) other servers.
	//
	// If the number of peers is odd:
	//  -All peers connect to (n - 1) / 2 servers.
	//
	// All connections are made starting with the index directly above the local peer's own in the sorted list,
	// wrapping around.
	//
	// For example, when there are 4 peers, each one would make connections as follows:
	// 1 -> 2 3
	// 2 -> 3 4
	// 3 -> 4
	// 4 -> 1
	// 
	// Or with 7 peers:
	// 1 -> 2 3 4
	// 2 -> 3 4 5
	// 3 -> 4 5 6
	// 4 -> 5 6 7
	// 5 -> 6 7 1
	// 6 -> 7 1 2
	// 7 -> 1 2 3
	//
	const int32 CeilConnections = FMath::CeilToInt((AllServerAddresses.Num() - 1) / 2.0f);
	const int32 FloorConnections = FMath::FloorToInt((AllServerAddresses.Num() - 1) / 2.0f);

	// When the number of total peers is even, peers in the first half of the list will connect to one more
	// peer than those in the second half of the list.
	// When the number of total peers is odd, all peers will connect to the same number of other peers.
	const int32 NumToConnectTo = LocalPeerIndex < (AllServerAddresses.Num() / 2) ? CeilConnections : FloorConnections;

	TSharedRef<FInternetAddr> RemoteAddress = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv4);

	FRandomStream RandomStream;
	RandomStream.GenerateNewSeed();

	for (int32 RemotePeerCount = 0; RemotePeerCount < NumToConnectTo; ++RemotePeerCount)
	{
		const int32 RemotePeerIndex = (LocalPeerIndex + RemotePeerCount + 1) % AllServerAddresses.Num();
		UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport: Initiating connection to RemotePeerIndex %d...", RemotePeerIndex);

		bool bIsAddressValid = false;
		RemoteAddress->SetIp(*AllServerAddresses[RemotePeerIndex], bIsAddressValid);
		check(bIsAddressValid);

		for (;;)
		{
			FUniqueSocket Socket = SocketSubsystem->CreateUniqueSocket(TEXT("Stream"), TEXT("FMultiServerTransport PeerSocket"), false);
			checkf(Socket, TEXT("FMultiServerTransport PeerSocket creation failed"));

			Socket->SetNoDelay(true);

			if(Socket->Connect(*RemoteAddress))
			{
				union
				{
					uint8 Nonce[NonceSize];
					struct { uint32 NonceA; uint32 NonceB; uint32 NonceC; };
				};

				static_assert(NonceSize == 12);
				NonceA = RandomStream.GetUnsignedInt();
				NonceB = RandomStream.GetUnsignedInt();
				NonceC = RandomStream.GetUnsignedInt();
				
				// when we initiate a connection, we are responsible for sending the magic number and initial auth packet
				uint8 AuthMessageBytes[AuthMessageSize];

				// the first NonceSize bytes are the random nonce
				FMemory::Memcpy(&AuthMessageBytes[0], &Nonce[0], NonceSize);

				// the last bytes are the HMAC SHA1
				static_assert(HMACHashSize == 20);
				FSHA1::HMACBuffer(SharedSessionKeySecret, SharedSessionKeySize, &Nonce[0], NonceSize, &AuthMessageBytes[AuthMessageSize - HMACHashSize]);

				// create the peer state and stage this directly in
				CreatePeerState(MoveTemp(Socket), AuthMessageBytes, AuthMessageSize);
				break;
			}
			else
			{
				UE_LOGF(LogMultiServerTransport, Warning, "FMultiServerTransport: Connection to RemotePeerIndex %d failed, retrying...", RemotePeerIndex);
			}

			FPlatformProcess::Sleep(0.1f);
		}
	}
}

FMultiServerTransport::FPendingPeer::EPendingPeerTickResult FMultiServerTransport::FPendingPeer::TickPendingPeer(const uint8* InSharedSessionKeySecret)
{
	// timeout?
	double NowTime = FPlatformTime::Seconds();

	bool bTimedOut = (NowTime - CreationTimeSeconds) > ConnectTimeout;
	bool bIsValid = Socket.IsValid();
	bool bPromoteToPeer = false;

	// validate the magic number?
	if (0 < MagicNumberOffset && MagicNumberOffset <= 4)
	{
		// if we have received any bytes at all we can at least partially validate the magic number (this allows
		// us to quickly reject invalid clients as soon as they send us anything at all)
		if (FMemory::Memcmp(&MagicNumberBuffer, &MagicNumber, MagicNumberOffset) != 0)
		{
			bIsValid = false;
			UE_LOGF(LogMultiServerTransport, Warning, "FMultiServerTransport: Pending Peer magic number BAD (offset %u)", MagicNumberOffset);
		}
	}
			
	if (MagicNumberOffset == 4)
	{
		// we have received the full magic number and validated it, now check out
		// the auth block
		if(AuthMessageBufferOffset == AuthMessageSize)
		{
			// validate the nonce
			static_assert(HMACHashSize == 20);
			uint8 HmacToValidate[HMACHashSize];
			FSHA1::HMACBuffer(InSharedSessionKeySecret, SharedSessionKeySize, &AuthMessageBuffer[0], NonceSize, &HmacToValidate[0]);

			if (FMemory::Memcmp(&HmacToValidate, &AuthMessageBuffer[AuthMessageSize - HMACHashSize], HMACHashSize) != 0)
			{
				bIsValid = false;
				UE_LOGF(LogMultiServerTransport, Warning, "FMultiServerTransport: NONCE FAILED");
			}
			else
			{
				bPromoteToPeer = true;
			}
		}
	}

	if (bPromoteToPeer)
	{
		return EPendingPeerTickResult::PromoteToPeer;
	}

	if (!bIsValid)
	{
		return EPendingPeerTickResult::IsInvalid;
	}

	if (bTimedOut)
	{
		return EPendingPeerTickResult::TimedOut;
	}

	return EPendingPeerTickResult::StillPending;
}

void FMultiServerTransport::FPendingPeer::HandlePendingPeerRecv()
{
	// are we reading the magic number or the auth message?
	uint8* RecvBuffer = nullptr;
	uint32* RecvOffset = nullptr;
	int32 RecvSize = 0;
	if (MagicNumberOffset < 4)
	{
		// magic number
		RecvOffset = &MagicNumberOffset;
		RecvBuffer = (uint8*)&MagicNumberBuffer;
		RecvSize = 4 - *RecvOffset;
	}
	else
	{
		// auth
		RecvOffset = &AuthMessageBufferOffset;
		RecvBuffer = (uint8*)&AuthMessageBuffer;
		RecvSize = AuthMessageSize - *RecvOffset;
	}

	int32 BytesRead = 0;
	if (Socket->Recv(RecvBuffer + *RecvOffset, RecvSize, BytesRead, ESocketReceiveFlags::None) && (BytesRead > 0))
	{
		check(BytesRead <= RecvSize);
		*RecvOffset += BytesRead;
	}
	else
	{
		// disconnected, dump it (will get cleaned up next iteration)
		Socket = nullptr;
	}
}

void FMultiServerTransport::FPeer::UpdateStats()
{
#if CSV_PROFILER_STATS
	if (bHasLastRTT)
	{
		FCsvProfiler::RecordCustomStat("RTT", CsvCategoryIndex, static_cast<int32>(LastRTT), ECsvCustomStatOp::Set);
	}
#endif
}

void FMultiServerTransport::FPeer::SendHandshakeMessage(FString& InLocalPeerId)
{
	FBufferArchive Ar;
	Ar << InLocalPeerId;

	FMessage Message;
	Message.Type = EMessageType::Handshake;
	Message.Data = MoveTemp(Ar);
	SendMessageQueue.Enqueue(MoveTemp(Message));
}

void FMultiServerTransport::FPeer::SendPingNetworkMessage()
{
	if (bWaitingForPong)
	{
		UE_LOGF(LogMultiServerTransport, Warning, "FMultiServerTransport: Still waiting for a response from a previous ping on peer %ls.", *RemotePeerId);
		return;
	}

	FMessage Message;
	Message.Type = EMessageType::PingNetwork;
	Message.Data.SetNumUninitialized(1); // FMultiServerTransport doesn't support blocks of size 0!
	SendMessageQueue.Enqueue(MoveTemp(Message));
	bWaitingForPong = true;

	// This time is set in StageOutgoingMessages() just before the message is sent over the network.
	PingSendTime = 0;
}

void FMultiServerTransport::FPeer::SendPongNetworkMessage()
{
	FMessage Message;
	Message.Type = EMessageType::PongNetwork;
	Message.Data.SetNumUninitialized(1); // FMultiServerTransport doesn't support blocks of size 0!
	SendMessageQueue.Enqueue(MoveTemp(Message));
}

void FMultiServerTransport::FPeer::ProcessReceivedPingMessage()
{
	SendPongNetworkMessage();
}

void FMultiServerTransport::FPeer::ProcessReceivedPongMessage()
{
	if (bWaitingForPong)
	{
		const uint64 CurrTimeMicroseconds = static_cast<uint64>(FPlatformTime::Seconds() * 1e6);
		
		LastRTT = (CurrTimeMicroseconds - PingSendTime);
		bHasLastRTT = true;
		bWaitingForPong = false;

		UE_LOGF(LogMultiServerTransport, Log, "FMultiServerTransport: Peer=%ls RTT=%lluus", *RemotePeerId, LastRTT);
	}
}

void FMultiServerTransport::FPeer::StageOutgoingMessages()
{
	// stage as much as possible
	for (;;)
	{
		uint32 StagingBufferUsedSpace = (SendStagingBufferPutIndex - SendStagingBufferGetIndex + SendStagingBufferSize) % SendStagingBufferSize;
		uint32 StagingBufferFreeSpace = (SendStagingBufferSize - 1) - StagingBufferUsedSpace;
			
		if ((StagingBufferFreeSpace > 0) && (!SendMessageQueue.IsEmpty()))
		{
			FMessage* MessageToStage = nullptr;
			if (SendStagingBufferPendingMessageOffset >= 0)
			{
				// we have already started staging the first message, and there is some free space so let's go
				MessageToStage = SendMessageQueue.Peek();
			}
			else
			{
				// do we have enough room in the buffer for the 4 byte size? If so, we can start staging this
				// message. Otherwise, we come back later.
				if (StagingBufferFreeSpace >= FMessageHeader::HeaderSize)
				{
					MessageToStage = SendMessageQueue.Peek();

					// All enqueud messages should have a valid type.
					ensure(MessageToStage->Type != EMessageType::Unknown);

					FMessageHeader Header;
					Header.Type = MessageToStage->Type;
					Header.Size = MessageToStage->Data.Num();

					const uint32 BytesWritten = Header.Serialize(SendStagingBuffer.Get(), SendStagingBufferSize, SendStagingBufferPutIndex);
					SendStagingBufferPendingMessageOffset = 0;
					StagingBufferFreeSpace -= BytesWritten;
					StagingBufferUsedSpace += BytesWritten;
				}
				else
				{
					// can't stage any more
					break;
				}
			}

			if (MessageToStage)
			{
				uint32 MessageSizeRemaining = MessageToStage->Data.Num() - SendStagingBufferPendingMessageOffset;

				uint32 MessageSizeToStage = MessageSizeRemaining;
				if (MessageSizeToStage > StagingBufferFreeSpace)
				{
					MessageSizeToStage = StagingBufferFreeSpace;
				}

				if (MessageSizeToStage > 0)
				{
					CopyMemoryIntoSplitBuffer(
						SendStagingBuffer.Get(), SendStagingBufferSize, SendStagingBufferPutIndex,
						&(MessageToStage->Data)[SendStagingBufferPendingMessageOffset], MessageSizeToStage);

					SendStagingBufferPutIndex = (SendStagingBufferPutIndex + MessageSizeToStage) % SendStagingBufferSize;
					SendStagingBufferPendingMessageOffset += MessageSizeToStage;

					if (SendStagingBufferPendingMessageOffset == MessageToStage->Data.Num())
					{
						// we staged the whole message
						SendStagingBufferPendingMessageOffset = -1;
						
						if (MessageToStage->Type == EMessageType::PingNetwork)
						{
							PingSendTime = static_cast<uint64>(FPlatformTime::Seconds() * 1e6);
						}

						// Remove the message from the queue. Clear MessageToStage because it is no longer a valid
						// pointer.
						FMessage TempMessage;
						SendMessageQueue.Dequeue(TempMessage);
						MessageToStage = nullptr;
					}
				}
			}
		}
		else
		{
			// can't stage any more
			break;
		}
	}
}

bool FMultiServerTransport::FPeer::HandlePeerSend()
{
	// send stuff out from the staging buffer
	uint32 SizeToSend = 0;

	// if the get and put are equal, we shouldn't have requested it be writable
	check(SendStagingBufferPutIndex != SendStagingBufferGetIndex);

	if (SendStagingBufferPutIndex > SendStagingBufferGetIndex)
	{
		// no wrap
		SizeToSend = SendStagingBufferPutIndex - SendStagingBufferGetIndex;
	}
	else
	{
		// wrap, we can only make a single Send() so just send up to the end of the buffer
		SizeToSend = SendStagingBufferSize - SendStagingBufferGetIndex;
	}

	int32 BytesSent = 0;
	if (!Socket->Send(&SendStagingBuffer[SendStagingBufferGetIndex], SizeToSend, BytesSent))
	{
		UE_LOGF(LogMultiServerTransport, Warning, "FMultiServerTransport socket send failed (endpoint disconnection) RemotePeerId=%ls", *RemotePeerId);
		return false;
	}

	SendStagingBufferGetIndex = (SendStagingBufferGetIndex + BytesSent) % SendStagingBufferSize;
	return true;
}

FMultiServerTransport::FPeer::EPeerRecvResult FMultiServerTransport::FPeer::HandlePeerRecv()
{
	uint32 StagingBufferUsedSpace = (RecvStagingBufferPutIndex - RecvStagingBufferGetIndex + RecvStagingBufferSize) % RecvStagingBufferSize;
	uint32 StagingBufferFreeSpace = (RecvStagingBufferSize - 1) - StagingBufferUsedSpace;

	// Read from socket into the circular staging buffer.
	// We can only offer a single contiguous region to Recv(), so if Put is
	// near the end of the buffer we recv up to the end, and the wraparound
	// portion will be picked up on the next iteration.
	uint32 RecvSize = FMath::Min(StagingBufferFreeSpace, RecvStagingBufferSize - RecvStagingBufferPutIndex);

	if (RecvSize > 0)
	{
		int32 BytesRead = 0;
		if (!Socket->Recv(RecvStagingBuffer.Get() + RecvStagingBufferPutIndex, RecvSize, BytesRead, ESocketReceiveFlags::None))
		{
			UE_LOGF(LogMultiServerTransport, Warning, "FMultiServerTransport socket recv failed (endpoint disconnection) RemotePeerId=%ls", *RemotePeerId);
			return EPeerRecvResult::Disconnected;
		}
		else
		{
			RecvStagingBufferPutIndex = (RecvStagingBufferPutIndex + BytesRead) % RecvStagingBufferSize;
			StagingBufferUsedSpace += BytesRead;
			StagingBufferFreeSpace -= BytesRead;
		}
	}

	bool bHandshakeReceived = false;

	// Assemble as many complete messages as possible from the staging buffer
	for (;;)
	{
		if (RecvMessageBuffer.Num() == 0)
		{
			// We need space for the header.
			if (StagingBufferUsedSpace < FMessageHeader::HeaderSize)
			{
				break;
			}

			FMessageHeader Header;
			const uint32 BytesRead = Header.Deserialize(RecvStagingBuffer.Get(), RecvStagingBufferSize, RecvStagingBufferGetIndex);
			StagingBufferUsedSpace -= BytesRead;

			RecvMessageType = Header.Type;
			RecvMessageBuffer.SetNumUninitialized(Header.Size);
			RecvMessageBufferOffset = 0;
		}

		// Copy body bytes from circular staging buffer into message buffer
		uint32 BodyBytesNeeded = RecvMessageBuffer.Num() - RecvMessageBufferOffset;
		uint32 ToCopy = FMath::Min(BodyBytesNeeded, StagingBufferUsedSpace);
		if (ToCopy > 0)
		{
			CopyMemoryFromSplitBuffer(
				RecvMessageBuffer.GetData() + RecvMessageBufferOffset,
				RecvStagingBuffer.Get(), RecvStagingBufferSize,
				RecvStagingBufferGetIndex, ToCopy);
			RecvStagingBufferGetIndex = (RecvStagingBufferGetIndex + ToCopy) % RecvStagingBufferSize;
			RecvMessageBufferOffset += ToCopy;
			StagingBufferUsedSpace -= ToCopy;
		}

		if (RecvMessageBufferOffset == (uint32)RecvMessageBuffer.Num())
		{
			// Complete message assembled
			if (RemotePeerId.IsEmpty())
			{
				ensure(RecvMessageType == EMessageType::Handshake);

				// this is the initial handshake - deserialize the remote peer id and signal
				// the caller so it can update transport-level connection state
				FMemoryReader HandshakeMessage(RecvMessageBuffer);
				HandshakeMessage << RemotePeerId;

				bHandshakeReceived = true;
			}
			else
			{
				ensure(RecvMessageType != EMessageType::Unknown && RecvMessageType != EMessageType::Handshake);

				switch (RecvMessageType)
				{
					case EMessageType::PingNetwork:
						ProcessReceivedPingMessage();
						break;
					case EMessageType::PongNetwork:
						ProcessReceivedPongMessage();
						break;
					default:
						// push it into the queue for the game thread
						FMessage Message;
						Message.Type = RecvMessageType;
						Message.Data = MoveTemp(RecvMessageBuffer);
						RecvMessageQueue.Enqueue(MoveTemp(Message));
				}
			}

			// reset for next message
			RecvMessageBuffer.Reset();
			RecvMessageBufferOffset = 0;
			RecvMessageType = EMessageType::Unknown;
		}
		else
		{
			break; // need more data for body
		}
	}

	return bHandshakeReceived ? EPeerRecvResult::HandshakeReceived : EPeerRecvResult::Ok;
}

uint32 FMultiServerTransport::Run()
{
	UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport: Thread startup");

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	InitiateOutboundConnections();

	if (AllServerAddresses.Num() <= 1)
	{
		AllEndpointsConnectedEventQueue.Enqueue(true);
	}

	TArray<FSocket*> Sockets;
	TArray<ISocketSubsystem::ESocketStateFlags> InOutSocketStates;

	while (bIsRunning)
	{
		//
		// send ping messages to all peers at a fixed frequency.
		//
		const double TimeSinceLastPing = (FPlatformTime::Seconds() - LastPingSeconds);
		if (TimeSinceLastPing >= 1.0)
		{
			for (int32 PeerIndex = 0; PeerIndex < PeerStates.Num(); PeerIndex++)
			{
				const TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];
				PeerState.Get()->SendPingNetworkMessage();
			}

			LastPingSeconds = FPlatformTime::Seconds();
		}

		//
		// tick pending peers
		//
		for (int32 PendingPeerIndex = 0; PendingPeerIndex < PendingPeerStates.Num();)
		{
			TUniquePtr<FPendingPeer>& PendingPeerState = PendingPeerStates[PendingPeerIndex];

			FPendingPeer::EPendingPeerTickResult TickResult = PendingPeerState->TickPendingPeer(SharedSessionKeySecret);

			if (TickResult == FPendingPeer::EPendingPeerTickResult::PromoteToPeer)
			{
				UE_LOGF(LogMultiServerTransport, Verbose, "FMultiServerTransport: PROMOTING TO PEER");
				CreatePeerState(MoveTemp(PendingPeerState->Socket), nullptr, 0);

				// dump it
				PendingPeerStates.RemoveAt(PendingPeerIndex);
			}
			else if ((TickResult == FPendingPeer::EPendingPeerTickResult::TimedOut) || (TickResult == FPendingPeer::EPendingPeerTickResult::IsInvalid))
			{
				PendingPeerStates.RemoveAt(PendingPeerIndex);
			}
			else
			{
				check(TickResult == FPendingPeer::EPendingPeerTickResult::StillPending);
				PendingPeerIndex++;
			}
		}

		//
		// pop messages to send into the staging buffers
		//
		for (int32 PeerIndex = 0; PeerIndex < PeerStates.Num(); PeerIndex++)
		{
			TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];
			PeerState->StageOutgoingMessages();
		}

		//
		// gather all of the sockets we care about
		//

		Sockets.Reset();
		InOutSocketStates.Reset();

		//
		// add the pending peers (only trying to recv from them)
		//
		const int32 PendingPeerCount = PendingPeerStates.Num();
		for (int32 PendingPeerIndex = 0; PendingPeerIndex < PendingPeerStates.Num(); PendingPeerIndex++)
		{
			TUniquePtr<FPendingPeer>& PendingPeerState = PendingPeerStates[PendingPeerIndex];

			uint8 RequestFlags = 0;
			RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Readable;
			RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Error;

			Sockets.Add(PendingPeerState->Socket.Get());
			InOutSocketStates.Add((ISocketSubsystem::ESocketStateFlags)RequestFlags);
		}

		//
		// add the connected peers (query recv always, query send if bytes are staged)
		//
		const int32 PeerCount = PeerStates.Num();
		for (int32 PeerIndex = 0; PeerIndex < PeerStates.Num(); PeerIndex++)
		{
			TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];

			uint8 RequestFlags = 0;
			RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Readable;
			RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Error;

			if (PeerState->SendStagingBufferPutIndex != PeerState->SendStagingBufferGetIndex)
			{
				RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Writable;
			}

			Sockets.Add(PeerState->Socket.Get());
			InOutSocketStates.Add((ISocketSubsystem::ESocketStateFlags)RequestFlags);
		}

		//
		// if we are still waiting for connections, add the listen socket (for new incoming connections)
		//
		uint32 ListenSocketIndex = 0;
		if (ListenSocket)
		{
			ListenSocketIndex = Sockets.Num();
			Sockets.Add(ListenSocket.Get());

			uint8 RequestFlags = 0;
			RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Readable;
			RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Error;
			InOutSocketStates.Add((ISocketSubsystem::ESocketStateFlags)RequestFlags);
		}

		//
		// add the thread wake signal
		//
		uint32 ThreadWakeSocketIndex = Sockets.Num();
		{
			Sockets.Add(LoopbackRecvSocket.Get());

			uint8 RequestFlags = 0;
			RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Readable;
			RequestFlags |= (uint8)ISocketSubsystem::ESocketStateFlags::Error;
			InOutSocketStates.Add((ISocketSubsystem::ESocketStateFlags)RequestFlags);
		}

		//
		// query sockets, blocking forever
		//
		SocketSubsystem->QuerySocketStateMany(Sockets, InOutSocketStates, FTimespan(-1));

		//
		// handle socket query results
		//
		for (int32 SocketIndex = 0; SocketIndex < Sockets.Num(); SocketIndex++)
		{
			FSocket* Socket = Sockets[SocketIndex];
			uint8 SocketState = (uint8)InOutSocketStates[SocketIndex];

			if (SocketState != 0)
			{
				if (SocketIndex < PendingPeerCount)
				{
					//
					// pending peer
					//
					TUniquePtr<FPendingPeer>& PendingPeerState = PendingPeerStates[SocketIndex];

					if (SocketState & (uint8)ISocketSubsystem::ESocketStateFlags::Error)
					{
						UE_LOGF(LogMultiServerTransport, Verbose, "FMultiServerTransport: error on pending socket %d", SocketIndex);

						// dump it (will get cleaned up next iteration)
						PendingPeerState->Socket = nullptr;
					}
					else if (SocketState & (uint8)ISocketSubsystem::ESocketStateFlags::Readable)
					{
						PendingPeerState->HandlePendingPeerRecv();
					}
				}
				else if (SocketIndex < PendingPeerCount + PeerCount)
				{
					//
					// peer
					//
					TUniquePtr<FPeer>& PeerState = PeerStates[SocketIndex - PendingPeerCount];

					if (SocketState & (uint8)ISocketSubsystem::ESocketStateFlags::Error)
					{
						UE_LOGF(LogMultiServerTransport, Warning, "FMultiServerTransport detected disconnection of peer");
						bIsRunning = false;
					}

					if (SocketState & (uint8)ISocketSubsystem::ESocketStateFlags::Writable)
					{
						if (!PeerState->HandlePeerSend())
						{
							bIsRunning = false;
						}
					}

					if (SocketState & (uint8)ISocketSubsystem::ESocketStateFlags::Readable)
					{
						FPeer::EPeerRecvResult RecvResult = PeerState->HandlePeerRecv();
						if (RecvResult == FPeer::EPeerRecvResult::Disconnected)
						{
							bIsRunning = false;
						}
						else if (RecvResult == FPeer::EPeerRecvResult::HandshakeReceived)
						{
							ConnectedEndpointCount++;
							if (ConnectedEndpointCount == AllServerAddresses.Num() - 1)
							{
								// all endpoints are established - tear down the listen socket
								UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport: All %d endpoints connected, tearing down listen socket", ConnectedEndpointCount);
								ListenSocket = nullptr;

								// and unblock the main thread
								AllEndpointsConnectedEventQueue.Enqueue(true);
							}
						}
					}
				}
				else if (ListenSocket && (SocketIndex == ListenSocketIndex))
				{
					check (Socket == ListenSocket.Get());

					if (SocketState & (uint8)ISocketSubsystem::ESocketStateFlags::Readable)
					{
						UE_LOGF(LogMultiServerTransport, Display, "FMultiServerTransport: Accepted connection...");

						// the listen socket has a connection request, accept it as a pending peer
						FSocket* NewPeerSocket = ListenSocket->Accept(TEXT("FMultiServerTransport PeerSocket"));
						CreatePendingPeerState(FUniqueSocket(NewPeerSocket));
					}
				}
				else if (SocketIndex == ThreadWakeSocketIndex)
				{
					check (Socket == LoopbackRecvSocket.Get());

					// drain the wake socket - just in case we've been woken up multiple times, try
					// to drain a bunch of signals at a time
					uint8 TempSignals[32];

					if (SocketState & (uint8)ISocketSubsystem::ESocketStateFlags::Readable)
					{
						int32 BytesRead = 0;
						if (!Socket->Recv(TempSignals, 32, BytesRead, ESocketReceiveFlags::None))
						{
							UE_LOGF(LogMultiServerTransport, Fatal, "FMultiServerTransport unexpected recv error on LoopbackRecvSocket.");
						}
					}
				}
			}
		}

		//
		// Update metrics
		//
		int32 AllPeerRTTAvg = 0;
		int32 AllPeerRTTAvgCount = 0;

		for (int32 PeerIndex = 0; PeerIndex < PeerStates.Num(); PeerIndex++)
		{
			TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];
			PeerState->UpdateStats();

			if (PeerState->bHasLastRTT)
			{
				AllPeerRTTAvg += PeerState->LastRTT;
				AllPeerRTTAvgCount++;
			}
		}

		if (AllPeerRTTAvgCount > 0)
		{
			AllPeerRTTAvg = static_cast<int32>(static_cast<float>(AllPeerRTTAvg) / static_cast<float>(AllPeerRTTAvgCount));
			CSV_CUSTOM_STAT(MultiServerTransport, RTTAvg, AllPeerRTTAvg, ECsvCustomStatOp::Set);
		}
	}

	return 0;
}

void FMultiServerTransport::SignalThreadWake()
{
	// write the byte
	uint8 TheByte = 0xEE;

	int32 BytesSent = 0;
	LoopbackSendSocket->Send(&TheByte, 1, BytesSent);

	check(BytesSent == 1);
}

UMultiServerTransportEndpoint* FMultiServerTransport::GetEndpointForRemotePeer(FStringView RemotePeerId) const
{
	for (int32 PeerIndex = 0; PeerIndex < PeerStates.Num(); PeerIndex++)
	{
		const TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];
		if (RemotePeerId.Equals(PeerState->RemotePeerId, ESearchCase::IgnoreCase))
		{
			return PeerState->Endpoint;
		}
	}

	return nullptr;
}

void FMultiServerTransport::ForEachEndpoint(TFunctionRef<void(UMultiServerTransportEndpoint*)> Operation) const
{
	for (int32 PeerIndex = 0; PeerIndex < PeerStates.Num(); PeerIndex++)
	{
		const TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];
		Operation(PeerState->Endpoint);
	}
}

bool FMultiServerTransport::GameThreadTick()
{
	// (this is expected to execute on the game thread, but in test harnesses we may 
	// be in a helper thread, so we need the FGCScopeGuard)
	FGCScopeGuard Guard;

	// dequeue messages from the endpoints and execute the RPCs
	for (int32 PeerIndex = 0; PeerIndex < PeerStates.Num(); PeerIndex++)
	{
		const TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];
		TObjectPtr<UMultiServerTransportEndpoint> PeerEndpoint = PeerState->Endpoint;

		for (;;)
		{
			TOptional<FMessage> RecvMessage = PeerState->RecvMessageQueue.Dequeue();
			if (!RecvMessage.IsSet())
			{
				break;
			}

			const EMessageType RecvMessageType = RecvMessage.GetValue().Type;
			TArray<uint8>& RecvMessageData = RecvMessage.GetValue().Data;

			switch (RecvMessageType)
			{
				case EMessageType::Regular:
					ProcessReceivedRegularMessage(PeerState.Get(), RecvMessageData);
					break;
				case EMessageType::PingNetwork:
				case EMessageType::PongNetwork:
					// These messages are processed in HandlePeerRecv().
					break;
				default:
					ensureMsgf(false, TEXT("FMultiServerTransport: Unexpected message type %d"), static_cast<int32>(RecvMessageType));
			}
		}
	}

	return bIsRunning.Load();
}

void FMultiServerTransport::ProcessReceivedRegularMessage(FPeer* PeerState, TArray<uint8>& Data)
{
	const uint32 AllocaBufferSize = 1024;
	uint8* AllocaBuffer = static_cast<uint8*>(FMemory_Alloca(AllocaBufferSize));

	// dispatch RPC to the endpoint
	FMultiServerTransportReader RPCMessage(Data);

	FName FunctionName;
	RPCMessage << FunctionName;

	UFunction* Function = PeerState->Endpoint->FindFunctionChecked(FunctionName);

	// allocate params
	uint32 ParmsSize = Function->ParmsSize;
	bool bAllocParms = ParmsSize > AllocaBufferSize;
	uint8* Parms = bAllocParms ? static_cast<uint8*>(FMemory::Malloc(ParmsSize)) : AllocaBuffer;
	FMemory::Memzero(Parms, Function->ParmsSize);

	// construct
	Function->InitializeStruct(Parms);

	// deserialize
	for (TFieldIterator<FProperty> ParamIt(Function); ParamIt && (ParamIt->PropertyFlags & CPF_Parm); ++ParamIt)
	{
		FProperty* Param = *ParamIt;

		const bool bIsInput = !Param->HasAnyPropertyFlags(CPF_OutParm) || Param->HasAnyPropertyFlags(CPF_ReferenceParm);
		if (bIsInput)
		{
			void* PropertyPtr = (uint8*)Parms + Param->GetOffset_ForUFunction();
			Param->SerializeItem(FStructuredArchiveFromArchive(RPCMessage).GetSlot(), PropertyPtr);
		}
	}

	// execute
	UE::Net::Private::FScopedRemoteRPCMode ReceivingRemoteRPC(Function, UE::Net::Private::ERemoteFunctionMode::Receiving);
	PeerState->Endpoint->ProcessEvent(Function, Parms);

	// destruct
	Function->DestroyStruct(Parms);

	if (bAllocParms)
	{
		FMemory::Free(Parms);
	}
}

void FMultiServerTransport::SendToPeer(int32 PeerIndex, TArray<uint8>&& Data)
{
	TUniquePtr<FPeer>& PeerState = PeerStates[PeerIndex];

	FMessage Message;
	Message.Type = EMessageType::Regular;
	Message.Data = MoveTemp(Data);

	PeerState->SendMessageQueue.Enqueue(MoveTemp(Message));
	SignalThreadWake();
}

FString UMultiServerTransportEndpoint::GetLocalPeerId() const
{
	return Transport->LocalPeerId;
}

FString UMultiServerTransportEndpoint::GetRemotePeerId() const
{
	TUniquePtr<FMultiServerTransport::FPeer>& PeerState = Transport->PeerStates[PeerIndex];

	return PeerState->RemotePeerId;
}

void UMultiServerTransportEndpoint::ProcessEvent(UFunction* Function, void* Parms)
{
	// (this is expected to execute on the game thread, but in test harnesses we may 
	// be in a helper thread, so we need the FGCScopeGuard)
	FGCScopeGuard Guard;

	check(Function->FunctionFlags & FUNC_Net);

	// are we the sender or receiver?
	if (UE::Net::Private::FCoreNetContext::Get()->GetCurrentRemoteFunctionMode() == UE::Net::Private::ERemoteFunctionMode::Sending)
	{
		// we are the sender - serialize and send it out
		TArray<uint8> RPCMessageBuffer;
		FMultiServerTransportWriter RPCMessage(RPCMessageBuffer);

		FName FunctionName = Function->GetFName();
		RPCMessage << FunctionName;

		for (TFieldIterator<FProperty> ParamIt(Function); ParamIt && (ParamIt->PropertyFlags & CPF_Parm); ++ParamIt)
		{
			FProperty* Param = *ParamIt;

			const bool bIsInput = !Param->HasAnyPropertyFlags(CPF_OutParm) || Param->HasAnyPropertyFlags(CPF_ReferenceParm);
			if (bIsInput)
			{
				void* PropertyPtr = (uint8*)Parms + Param->GetOffset_ForUFunction();
				Param->SerializeItem(FStructuredArchiveFromArchive(RPCMessage).GetSlot(), PropertyPtr);
			}
		}

		// send it out!
		UE_AUTORTFM_ONCOMMIT(this, RPCMessageBuffer)
		{
			Transport->SendToPeer(PeerIndex, MoveTemp(RPCMessageBuffer));
		};
	}
	else
	{
		// execute locally
		FFrame NewStack(this, Function, Parms, nullptr, Function->ChildProperties);
		const bool bHasReturn = Function->ReturnValueOffset != MAX_uint16;
		uint8* ReturnAddr = bHasReturn ? ((uint8*)Parms + Function->ReturnValueOffset) : nullptr;
		Function->Invoke(this, NewStack, ReturnAddr);
	}
}
