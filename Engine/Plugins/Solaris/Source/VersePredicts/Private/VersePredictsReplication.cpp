// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePredictsReplication.h"

#if WITH_ENGINE
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "VersePredictsNetAnalytics.h"
#include "WorldTickDriver.h"
#endif

#include "Algo/AnyOf.h"
#include "Compression/lz4.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "VerseNativeCVars.h"
#include "VersePredictsLogging.h"
#include "VersePredictsModuleHooks.h"
#include "VersePredictsSerialization.h"
#include "VersePredictsTestHooks.h"

#if !WITH_ENGINE
#include "VersePredictsTesting.h"
#endif

static TArray<uint8> LZ4Compress(const TArray<uint8>& InData);
static bool LZ4Decompress(const TArray<uint8>& CompressedData, int32 UncompressedSize, TArray<uint8>& OutData);

static float GPredictsReplicationDelaySeconds = 0;
static FAutoConsoleVariableRef CVarPredictsReplicationDelaySeconds(
	TEXT("Verse.Predicts.ReplicationDelaySeconds"),
	GPredictsReplicationDelaySeconds,
	TEXT("Seconds from the first dirty mark to the replication pass that sends it. 0 sends on the next tick."));

using FRepContext = VersePredictsNet::FReplicationContext;
#if !WITH_ENGINE
namespace TestEnv = Verse::Predicts::Testing;
#endif

FVersePredictsReplication::FClientInfo* FVersePredictsReplication::FindClientForPlayer(APlayerController* Player)
{
	for (auto& [_, Client] : AllClients)
	{
		// TODO: comparing pointers might be insufficient; instead we might need to compare
		//		 PC->PlayerState->GetUniqueId() values.
		if (Client.Player == Player)
		{
			return &Client;
		}
	}

	return nullptr;
}

void FVersePredictsReplication::OnPlayerJoined(APlayerController* Player)
{
	if (!Player)
	{
		return;
	}

	if (FindClientForPlayer(Player))
	{
		return;
	}

	FClientInfo Info;
	Info.Player = Player;
	Info.State = FClientInfo::EState::WaitForConnection;

	AVersePredictsClientConnection* Conn;

#if WITH_ENGINE
	FActorSpawnParameters Params;
	Params.Owner = Player;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	UWorld* World = Player->GetWorld();
	check(World);
	Conn = World->SpawnActor<AVersePredictsClientConnection>(
		AVersePredictsClientConnection::StaticClass(),
		FVector::ZeroVector,
		FRotator::ZeroRotator,
		Params);
	Conn->Server_SetNodeID(FVersePredictsNode{AllocClientID()});
#else
	Conn = NewObject<AVersePredictsClientConnection>();
	const FVersePredictsNode Node = FVersePredictsNode{Player->PlayerId};
	check(Node.IsClient());
	check(FreeClientIDs.Contains(Node));
	FreeClientIDs.Remove(Node);
	Conn->Server_SetNodeID(Node);

	PredictsHooks::CallAfterNextTick(0.1f, FVersePredictsNode::Server(), [MaybeConn = MakeWeakObjectPtr(Conn)]
	{
		if (AVersePredictsClientConnection* Conn = MaybeConn.Get())
		{
			// unit test env: simulate these two having replicated over
			TGuardValue DebugNetModeGuard{TestEnv::NodeID, Conn->NodeID()};
			Conn->OnRep_Owner();
			Conn->OnRep_NodeID();
		}
	});
#endif

	Info.Connection = Conn;

	AllClients.Add(Info.Connection->NodeID(), Info);

	/** A client that left stays in AllClients until the next replication pass prunes it. */
	int32 NumValidClients = 0;
	for (const auto& [_, Client] : AllClients)
	{
		NumValidClients += Client.IsValid() ? 1 : 0;
	}
	Stats.PeakClients = FMath::Max(Stats.PeakClients, NumValidClients);
#if WITH_ENGINE
	TryRegisterNetAnalytics(Player->GetWorld());
#endif
}

#if WITH_ENGINE
void FVersePredictsReplication::TryRegisterNetAnalytics(UWorld* World)
{
	const UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
	if (NetDriver == nullptr || !NetDriver->AnalyticsAggregator.IsValid() || GameNetDriverAnalytics.HasSameObject(NetDriver->AnalyticsAggregator.Get()))
	{
		return;
	}

	if (NetDriver->AnalyticsAggregator->IsAnalyticsDataEnabled("VersePredicts.ServerStats") && REGISTER_NET_ANALYTICS(NetDriver->AnalyticsAggregator, FVersePredictsServerAnalyticsData, "VersePredicts.ServerStats").IsValid())
	{
		GameNetDriverAnalytics = NetDriver->AnalyticsAggregator;
	}
}
#endif

void FVersePredictsReplication::OnClientConnectionReady(AVersePredictsClientConnection* Connection)
{
	FClientInfo* Client = AllClients.Find(Connection->NodeID());
	if (!Client)
	{
		PREDICTS_LOG(Verbose, FVersePredictsNode::Server(),
			"OnClientConnectionReady: unknown connection %p; ignoring", Connection);
		return;
	}

	check(Client->State == FClientInfo::EState::WaitForConnection);
	Client->State = FClientInfo::EState::WaitForInitialSync;
	bAllClientsHadInitialSync = false;

#if WITH_ENGINE
	if (UNetConnection* NetConn = Connection->GetNetConnection())
	{
		NodeByConnectionID.Add(
			NetConn->GetConnectionHandle().GetParentConnectionId(), Connection->NodeID());
	}
#endif
}

bool FVersePredictsReplication::IsKnownClientConnection(FVersePredictsNode NodeID)
{
	return nullptr != AllClients.Find(NodeID);
}

bool FVersePredictsReplication::HasClients()
{
	return !AllClients.IsEmpty();
}

UNetConnection* FVersePredictsReplication::GetClientConnection(FVersePredictsNode ClientNode)
{
	FClientInfo* Client = AllClients.Find(ClientNode);
	check(Client);
	return Client->Connection->GetNetConnection();
}

APlayerController* FVersePredictsReplication::GetClientPlayer(FVersePredictsNode ClientNode)
{
	FClientInfo* Client = AllClients.Find(ClientNode);
	check(Client);
	return Client->Player.Get();
}

void FVersePredictsReplication::MarkDirty()
{
	if (AllClients.IsEmpty())
	{
		return;
	}

	if (bReplicating)
	{
		return;
	}
	bReplicating = true;

	PredictsHooks::CallAfterNextTick(FMath::Max(0.0f, GPredictsReplicationDelaySeconds), FVersePredictsNode::Server(), [this]
	{
		ServerReplicateToClients();
	});
}

static bool CompressIntoChunk(TArray<uint8>&& Uncompressed, VersePredictsNet::FChunk& OutChunk)
{
	if (Uncompressed.IsEmpty())
	{
		return false;
	}

	if (Uncompressed.Num() <= VersePredictsNet::Config::PacketCompressionThresholdBytes)
	{
		FMemoryWriter Writer{Uncompressed, /* bPersistent = */ false, /* bAppend = */ true};
		int32 Zero{0}; // 0 means "not compressed"
		Writer << Zero;
		OutChunk.Data = ::MoveTemp(Uncompressed);
		return false;
	}

	int32 UncompressedSize = Uncompressed.Num();
	TArray<uint8> Compressed = LZ4Compress(Uncompressed);
	FMemoryWriter Writer{Compressed, /* bPersistent = */ false, /* bAppend = */ true};
	Writer << UncompressedSize; // append uncompressed size for decompressor
	OutChunk.Data = ::MoveTemp(Compressed);
	return true;
}

void FVersePredictsReplication::ServerMakeOutgoingPayload(FOutgoingPayload& Payload, FRepContext& RepContext)
{
	RepContext.ClientNode = Payload.Node;

	// main payload
	{
		TArray<uint8> Uncompressed;
		FMemoryWriter Writer{Uncompressed};

		uint64 ServerFrame{0};
#if WITH_ENGINE
		if (const FClientInfo* Client = AllClients.Find(Payload.Node))
		{
			if (const APlayerController* Player = Client->Player.Get())
			{
				if (const UWorld* World = Player->GetWorld())
				{
					if (const IWorldTickDriver* Driver = World->GetWorldTickDriver())
					{
						if (Driver->WantsToDriveWorld(World))
						{
							const TOptional<UE::WorldTickDriver::FSimFrameType> SimulationFrame = Driver->GetSimulationFrame(World);
							if (SimulationFrame.IsSet())
							{
								/** The payload is the state at the end of this frame, which the client applies at the start of the next, so it is stamped frame + 1. */
								ServerFrame = SimulationFrame.GetValue() + 1;
							}
						}
					}
				}
			}
		}
#endif
		Writer << ServerFrame;

		RepContext.Ar = &Writer;
		RepContext.bServerSerializedAnything = false;
		PredictsSerializeTopLevelSave(RepContext);

		if (RepContext.bServerSerializedAnything)
		{
			Uncompressed.SetNum(Writer.Tell(), EAllowShrinking::No);
			int32 UncompressedSize = Uncompressed.Num();
			PREDICTS_LOG(Verbose, FVersePredictsNode::Server(), "outgoing payload size: %d bytes",
				UncompressedSize);
			const bool bCompressed = CompressIntoChunk(::MoveTemp(Uncompressed), Payload.Chunk);
			if (bCompressed)
			{
				PREDICTS_LOG(Verbose, FVersePredictsNode::Server(), "\t compressed size: %d bytes (%d%% smaller)",
					Payload.Chunk.Data.Num(), int32(100 * (1.0 - Payload.Chunk.Data.Num() / float(UncompressedSize))));
			}
		}
	}

	// OOB payload: relevancy changes and dead Object cells.
	// DeadBit encodes relevancy: set = irrelevant/dead, clear = relevant.
	check(RepContext.NetRelevancyState);
	bool bWroteOOB = false;
	{
		TArray<uint8> Uncompressed;
		FMemoryWriter Writer{Uncompressed};

		for (auto& [CellID, Nodes] : RepContext.NetRelevancyState->Changes)
		{
			if (!Nodes.Remove(RepContext.ClientNode))
			{
				continue;
			}
			uint32 Slot = CellID.Seq();
			bool bRelevant = RepContext.NetRelevancyState->IsRelevant(RepContext.ClientNode.Value, Slot);
			FVersePredictsID WireID = bRelevant ? CellID : CellID.AsDead();
			Writer << WireID.Value;
		}

		for (FVersePredictsID CellID : *RepContext.DeadCells)
		{
			if (CellID.Kind() != EPredictsKind::Object)
			{
				continue;
			}
			FVersePredictsID DeadID = CellID.AsDead();
			Writer << DeadID.Value;
		}

		if (!Uncompressed.IsEmpty())
		{
			PREDICTS_LOG(Verbose, FVersePredictsNode::Server(), "outgoing OOB size: %d bytes",
				Uncompressed.Num());
			CompressIntoChunk(::MoveTemp(Uncompressed), Payload.OOBChunk);
			bWroteOOB = true;
		}
	}

	if (RepContext.bServerSerializedAnything || bWroteOOB)
	{
		++Stats.NumPayloads;
	}

	if (Payload.IsEmpty())
	{
		PREDICTS_LOG(Verbose, FVersePredictsNode::Server(), "no data to send to %ls; skipping",
			*DebugStr(Payload.Node));
		return;
	}

#if !UE_BUILD_SHIPPING
	// Only a payload with a main chunk counts, because that is what the client counts. Field writes travel only in the main chunk, so an
	// OOB-only payload carries nothing a test could wait on.
	if (FClientInfo* Client = AllClients.Find(Payload.Node); Client && Client->Connection.IsValid() && !Payload.Chunk.Data.IsEmpty())
	{
		const int32 PayloadIndex = ++Client->Connection->PayloadsBuiltCount;
		if (VersePredictsTest::ServerOnPayloadBuilt.IsBound())
		{
			VersePredictsTest::ServerOnPayloadBuilt.Broadcast(Client->Player.Get(), PayloadIndex);
		}
	}
#endif
}

void FVersePredictsReplication::ServerRemoveStaleClients()
{
	PREDICTS_LOG_SCOPE(Verbose, FVersePredictsNode::Server(), "%s", __FUNCTION__);

	VersePredictsNet::FNodeSet DeadNodes;

	for (auto It = AllClients.CreateIterator(); It; ++It)
	{
		auto& [Node, Client] = *It;
		if (Client.IsValid())
		{
			continue;
		}

		PREDICTS_LOG(VeryVerbose, FVersePredictsNode::Server(), "apparently disconnected: %ls", *DebugStr(Node));

		DeadNodes.Add(Node);
		for (auto MapIt = NodeByConnectionID.CreateIterator(); MapIt; ++MapIt)
		{
			if (MapIt->Value == Node)
			{
				MapIt.RemoveCurrent();
				break;
			}
		}
		It.RemoveCurrent();
	}

	for (auto It = OutgoingPayloads.CreateIterator(); It; ++It)
	{
		if (!AllClients.Contains(It->Node))
		{
			It.RemoveCurrent();
		}
	}

	PredictsHooks::RemoveStaleClients(DeadNodes);
	FreeClientIDs.Add(DeadNodes);
}

void FVersePredictsReplication::ServerReplicateToClients()
{
#if !WITH_ENGINE
	// TODO: add multiplayer support to the frankentest env
	check(TestEnv::GetTestMode() == TestEnv::ETestMode::ServerAndClient || AllClients.Num() <= 1);
#endif

	PREDICTS_LOG_SCOPE(Verbose, FVersePredictsNode::Server(), "%s", __FUNCTION__);

	check(bReplicating);
	bReplicating = false;

	ServerRemoveStaleClients();

	if (AllClients.IsEmpty())
	{
		return;
	}

#if !WITH_ENGINE
	if (TestEnv::IsFrankenClient())
	{
		AVersePredictsClientConnection* ClientConnection{nullptr};
		ForEachReadyClient([&](FVersePredictsNode Node) {
			ClientConnection = AllClients.FindChecked(Node).Connection.Get();
		});
		check(ClientConnection);

		while (TestEnv::ClientReadReplicationSignal())
		{
			TArray<uint8> Packet;
			TestEnv::ClientRead(Packet);
			ClientConnection->Client_ReceiveDataFromServer(Packet);
		}
		return;
	}
#endif

	if (OutgoingPayloads.IsEmpty())
	{
		bAllClientsHadInitialSync = true;
		for (auto& [Node, Client] : AllClients)
		{
			switch (Client.State)
			{
			case FClientInfo::EState::WaitForConnection:
				// skip
				break;
			case FClientInfo::EState::WaitForInitialSync:
				Client.State = FClientInfo::EState::HadInitialSync;
				[[fallthrough]];
			case FClientInfo::EState::HadInitialSync:
				OutgoingPayloads.Add(FOutgoingPayload{Node});
				break;
			}
		}

		if (!OutgoingPayloads.IsEmpty())
		{
			FRepContext RepContext;
			RepContext.Ar = nullptr;
			RepContext.CallerNode = FVersePredictsNode::Server();
			PredictsHooks::PreReplication(RepContext);
			for (FOutgoingPayload& Payload : OutgoingPayloads)
			{
				ServerMakeOutgoingPayload(Payload, RepContext);
			}
			PredictsHooks::PostReplication(RepContext);
		}
	}

	auto&& SendChunk = [&](FOutgoingPayload& Payload)
	{
		if (Payload.IsEmpty())
		{
			return false;
		}

		TArray<uint8> Packet;
		FMemoryWriter PacketWriter{Packet};
		ServerWriteOneOutgoingPayloadChunk(PacketWriter, Payload);
		if (Packet.IsEmpty())
		{
			return false;
		}

		FClientInfo* Client = AllClients.Find(Payload.Node);
		check(Client && Client->IsValid());
		Stats.BytesSent += Packet.Num();

#if WITH_ENGINE
		Client->Connection->Client_ReceiveDataFromServer(Packet);
#else
		if (TestEnv::GetTestMode() == TestEnv::ETestMode::ServerOnly)
		{
			TestEnv::ClientWriteReplicationSignal(true);
			TestEnv::ClientWrite(Packet);
		}
		else
		{
			Client->Connection->Client_ReceiveDataFromServer(Packet);
		}
#endif
		return true;
	};

	bool bSentAnything{false};
	for (TArray<FOutgoingPayload>::TIterator PayloadIt{OutgoingPayloads.CreateIterator()}; PayloadIt; ++PayloadIt)
	{
		bSentAnything |= SendChunk(*PayloadIt);
		if (PayloadIt->IsEmpty())
		{
			PayloadIt.RemoveCurrentSwap(EAllowShrinking::No);
		}
	}

	if (!bSentAnything)
	{
		OutgoingPayloads = {};

		if (bAllClientsHadInitialSync)
		{
#if !WITH_ENGINE
			if (TestEnv::GetTestMode() == TestEnv::ETestMode::ServerOnly)
			{
				TestEnv::ClientWriteReplicationSignal(false);
			}
#endif
			return;
		}
	}

	MarkDirty();
}

static void WriteOneChunk(FArchive& NetAr, VersePredictsNet::FChunk& Chunk, int32 Budget)
{
	if (Chunk.Data.IsEmpty())
	{
		VersePredictsNet::FChunkHeader Header;
		Header.bIsLastChunk = true;
		Header.ChunkOffset = 0;
		Header.ChunkSize = 0;
		PredictsSerializeChunkHeader(Header, NetAr);
		return;
	}

	VersePredictsNet::FChunkHeader Header;
	Header.ChunkSize = FMath::Min(Budget, Chunk.Data.Num() - Chunk.Pos);
	Header.ChunkOffset = Chunk.Pos;

	const int32 NextPos = Chunk.Pos + Header.ChunkSize;
	Header.bIsLastChunk = NextPos == Chunk.Data.Num();

	PredictsSerializeChunkHeader(Header, NetAr);
	NetAr.Serialize(&Chunk.Data[Chunk.Pos], Header.ChunkSize);

	if (Header.bIsLastChunk)
	{
		Chunk = {};
	}
	else
	{
		Chunk.Pos = NextPos;
	}
}

void FVersePredictsReplication::ServerWriteOneOutgoingPayloadChunk(FArchive& NetAr, FOutgoingPayload& Payload)
{
	static constexpr int32 ChunkBudget =
		VersePredictsNet::Config::ReplicationChunkSizeBytes - sizeof(VersePredictsNet::FChunkHeader);
	static_assert(ChunkBudget > 0);

	PREDICTS_LOG(Verbose, FVersePredictsNode::Server(), "send to %ls (payload %d bytes remaining, oob %d bytes remaining)",
		*DebugStr(Payload.Node), Payload.Chunk.Data.Num() - Payload.Chunk.Pos, Payload.OOBChunk.Data.Num() - Payload.OOBChunk.Pos);

	WriteOneChunk(NetAr, Payload.Chunk, ChunkBudget);
	WriteOneChunk(NetAr, Payload.OOBChunk, ChunkBudget);
}

#if !WITH_ENGINE
void FVersePredictsReplication::AddReferencedObjects(FReferenceCollector& Collector)
{
	// when running in the engine client connections are transitively kept alive by their parent
	// APlayerController. when running tests we have to keep connections alive explicitly:
	for (auto& [Node, Client] : AllClients)
	{
		Collector.AddReferencedObject(Client.Connection);
		Collector.AddReferencedObject(Client.Player);
	}
}
#endif

AVersePredictsClientConnection::AVersePredictsClientConnection()
{
#if WITH_ENGINE
	// nb: these flags must be set here (not after construction) because engine systems use the
	//	   initial values of these fields to determine replication/relevancy policy, and don't
	//	   re-read them later
	bAlwaysRelevant = true;
	bReplicates = true;
	bOnlyRelevantToOwner = true;
#endif
}

void AVersePredictsClientConnection::BeginDestroy()
{
	DiscardPendingClientUpdate();
	Super::BeginDestroy();
}

void AVersePredictsClientConnection::DiscardPendingClientUpdate()
{
	for (auto& [_, PendingVars] : PendingClientUpdate.AllPredictsVars)
	{
		for (auto& [FieldName, VarRef] : PendingVars)
		{
			if (VarRef.Data)
			{
				VarRef.Prop->DestroyValue(VarRef.Data);
				FMemory::Free(VarRef.Data);
			}
		}
	}
	PendingClientUpdate = {};
}

void AVersePredictsClientConnection::Server_SetNodeID(FVersePredictsNode NodeID)
{
	check(NodeID.IsClient());
	RawNodeID = NodeID;
#if WITH_ENGINE
	MARK_PROPERTY_DIRTY_FROM_NAME(AVersePredictsClientConnection, RawNodeID, this);
#endif
}

#if WITH_ENGINE
void AVersePredictsClientConnection::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(AVersePredictsClientConnection, RawNodeID, Params);
}
#endif

void AVersePredictsClientConnection::OnRep_Owner()
{
	Super::OnRep_Owner();
	TryRequestInitialSyncFromServer();
}

void AVersePredictsClientConnection::OnRep_NodeID()
{
	TryRequestInitialSyncFromServer();
}

void AVersePredictsClientConnection::TryRequestInitialSyncFromServer()
{
	if (State != EState::Connecting)
	{
		return;
	}
#if WITH_ENGINE
	if (!GetOwner())
	{
		return;
	}
#endif
	if (!NodeID().IsValid())
	{
		return;
	}

#if WITH_ENGINE
	UWorld* World = GetWorld();
	check(World);
	check(World->IsGameWorld());
#endif

	if (!NodeID().IsClient())
	{
		return;
	}

	PREDICTS_LOG(Verbose, NodeID(), "predicts-net-ready; telling server");
	State = EState::Connected;
	PredictsHooks::OnClientConnectionReady(NodeID(), this);
	Server_OnClientConnectionReady();
}

/** Returns false, with OutData unspecified, when the payload is too short to hold its size or doesn't decompress. */
static bool DecompressPayload(VersePredictsNet::FChunk& Pending, TArray<uint8>& OutData)
{
	if (Pending.Data.IsEmpty())
	{
		OutData.Reset();
		return true;
	}

	const int32 DataSize{Pending.Data.Num() - 4};
	if (DataSize < 0)
	{
		UE_LOGF(LogVersePredicts, Warning, "Invalid <predicts> payload: %d byte(s) is too short to hold its size.", Pending.Data.Num());
		return false;
	}

	FMemoryReader Reader{Pending.Data};
	Reader.Seek(DataSize); // uncompressed size stored at the end

	int32 UncompressedSize{0};
	Reader << UncompressedSize;

	if (UncompressedSize == 0)
	{
		Pending.Data.SetNum(DataSize, EAllowShrinking::No);
		OutData = MoveTemp(Pending.Data);
		return true;
	}

	Pending.Data.SetNum(DataSize, EAllowShrinking::No);

	if (!LZ4Decompress(Pending.Data, UncompressedSize, OutData))
	{
		UE_LOGF(LogVersePredicts, Warning, "Invalid <predicts> payload: LZ4 decompression failed (compressed size %d, original size %d).",
			Pending.Data.Num(), UncompressedSize);
		return false;
	}
	return true;
}

void AVersePredictsClientConnection::Client_ReceiveDataFromServer_Implementation(const TArray<uint8>& Packet)
{
	if (State == EState::Stale)
	{
		PREDICTS_LOG(VeryVerbose, NodeID(), "ignore server packet (stale connection)");
		return;
	}

#if !WITH_ENGINE
	TGuardValue DebugNetModeGuard{TestEnv::NodeID, NodeID()};
#endif
	PREDICTS_LOG_SCOPE(VeryVerbose, NodeID(), "got packet from server (size = %d)", Packet.Num());

	if (ClientStats != nullptr)
	{
		ClientStats->BytesReceived += Packet.Num();
	}

	FMemoryReader PacketReader{Packet};
	bool bHaveCompletePayload = false;
	bool bHaveCompleteOOB = false;
	if (!ReadOnePayloadChunk(PacketReader, PendingPayload, bHaveCompletePayload)
		|| !ReadOnePayloadChunk(PacketReader, PendingOOBPayload, bHaveCompleteOOB)
		|| !PacketReader.AtEnd())
	{
		ClientHandleDataStreamDesync();
		return;
	}

	if (bHaveCompleteOOB)
	{
		PREDICTS_LOG(VeryVerbose, NodeID(), "apply OOB data");

		TArray<uint8> OOBData;
		if (!DecompressPayload(PendingOOBPayload, OOBData))
		{
			ClientHandleDataStreamDesync();
			return;
		}
		PendingOOBPayload = {};

		check(ClientObjectRelevancy);
		FMemoryReader OOBReader{OOBData};
		while (!OOBReader.AtEnd())
		{
			FVersePredictsID CellID;
			OOBReader << CellID.Value;
			bool bRelevant = !CellID.IsDead();
			CellID = CellID.ClearDead();
			ClientObjectRelevancy->Add(CellID, bRelevant);
		}
	}

	if (!bHaveCompletePayload)
	{
		return;
	}

	QueuedCompressedPayloads.Add(new TArray<uint8>{MoveTemp(PendingPayload.Data)});
	PendingPayload = {};
	TryAdvancePayloadQueue();
}

bool AVersePredictsClientConnection::ReadOnePayloadChunk(FArchive& NetAr, VersePredictsNet::FChunk& PendingChunk, bool& bOutIsComplete)
{
	VersePredictsNet::FChunkHeader Header;
	PredictsSerializeChunkHeader(Header, NetAr);

	const int64 BytesLeft = NetAr.TotalSize() - NetAr.Tell();
	if (NetAr.IsError() || Header.ChunkOffset != PendingChunk.Pos || Header.ChunkSize < 0 || Header.ChunkSize > BytesLeft)
	{
		UE_LOGF(LogVersePredicts, Warning, "Invalid <predicts> data chunk: offset %d (expected %d), size %d, %lld byte(s) left in the packet.",
			Header.ChunkOffset, PendingChunk.Pos, Header.ChunkSize, BytesLeft);
		return false;
	}

	if (Header.ChunkSize > 0)
	{
		PendingChunk.Data.AddUninitialized(Header.ChunkSize);
		NetAr.Serialize(&PendingChunk.Data[PendingChunk.Pos], Header.ChunkSize);
		PendingChunk.Pos += Header.ChunkSize;
	}

	bOutIsComplete = Header.bIsLastChunk != 0;
	return true;
}

/** The server can't be asked to resend lost stream data, and later payloads would build on state this client never received. */
void AVersePredictsClientConnection::ClientHandleDataStreamDesync()
{
	PREDICTS_LOG(Error, NodeID(), "the server's <predicts> data stream is out of step; no longer applying <predicts> data from the server");

	const FVersePredictsNode Node = NodeID();
	PendingPayload = {};
	PendingOOBPayload = {};
	CurrentPayload = {};
	QueuedCompressedPayloads.Empty();
	DiscardPendingClientUpdate();
	MarkStale();
	PredictsHooks::ClientOnDataStreamDesync(Node);
}

void AVersePredictsClientConnection::TryAdvancePayloadQueue()
{
	PREDICTS_LOG_SCOPE(Verbose, NodeID(), "%s", __FUNCTION__);

	if (State == EState::Stale)
	{
		return;
	}

	for (;;)
	{
		if (CurrentPayload.Pos >= CurrentPayload.Data.Num())
		{
			if (QueuedCompressedPayloads.IsEmpty())
			{
				return;
			}

			PREDICTS_LOG(Verbose, NodeID(), "advancing payload queue (%d remaining)",
				QueuedCompressedPayloads.Num());

			VersePredictsNet::FChunk Compressed;
			Compressed.Data = MoveTemp(QueuedCompressedPayloads[0]);
			QueuedCompressedPayloads.RemoveAt(0);

#if !UE_BUILD_SHIPPING
			// Counted here rather than per apply. A main chunk arrives as one non-empty payload, but every packet with no main-chunk data, such as
			// one carrying only OOB data, also queues an empty one, and a retried payload is applied later without being taken off the queue again.
			if (!Compressed.Data.IsEmpty())
			{
				++PayloadsAppliedCount;
			}
#endif

			if (!DecompressPayload(Compressed, CurrentPayload.Data))
			{
				ClientHandleDataStreamDesync();
				return;
			}
			CurrentPayload.Pos = 0;

			/** Each payload starts with the server frame it was serialized at; 0 when it carries nothing. */
			CurrentPayloadServerFrame = 0;
			if (!CurrentPayload.Data.IsEmpty())
			{
				FMemoryReader FrameReader{CurrentPayload.Data};
				FrameReader << CurrentPayloadServerFrame;
				CurrentPayload.Pos = FrameReader.Tell();
			}
		}

		FMemoryReader PayloadReader{CurrentPayload.Data};
		PayloadReader.Seek(CurrentPayload.Pos);
		ClientHandleNetUpdate(&PayloadReader);
		CurrentPayload.Pos = PayloadReader.Tell();

		if (CurrentPayload.Pos < CurrentPayload.Data.Num())
		{
			return;
		}
	}
}

void AVersePredictsClientConnection::ClientHandleNetUpdate(FArchive* Ar)
{
	PREDICTS_LOG_SCOPE(Verbose, NodeID(), "ClientHandleNetUpdate");
	check(NodeID().IsClient());

	FRepContext RepContext;
	RepContext.Ar = Ar;
	RepContext.CallerNode = NodeID();
	RepContext.ClientNode = NodeID();
	RepContext.ClientPostReplicationThunks = &PendingClientUpdate.ClientPostReplicationThunks;
	PredictsHooks::PreReplication(RepContext);

	FRepContext ClientRepContext{RepContext};

	ClientRepContext.GetObjectField = [&](FVersePredictsID ObjectCellID, const FAnsiString& FieldName, VersePredictsNet::FValueRef& OutRef)
	{
		PREDICTS_LOG_SCOPE(VeryVerbose, NodeID(), "get field %ls.%s", *DebugStr(ObjectCellID), *FieldName);

		VersePredictsNet::FValueRef DestRef;
		RepContext.GetObjectField(ObjectCellID, FieldName, DestRef);
		check(DestRef.IsValid());

		VersePredictsNet::FValueRef& TempRef = PendingClientUpdate.AllPredictsVars.FindOrAdd(ObjectCellID).FindOrAdd(FieldName);
		if (!TempRef.IsValid())
		{
			TempRef.Prop = DestRef.Prop;
			TempRef.Data = DestRef.Prop->AllocateAndInitializeValue();
		}
		check(TempRef.IsValid());
		OutRef = TempRef;
	};

	ClientRepContext.DeadCells = &PendingClientUpdate.DeadCells;
	ClientRepContext.ClientPendingFuncCells = &PendingClientUpdate.PendingFuncCells;

	if (Ar)
	{
		PredictsSerializeTopLevelLoad(ClientRepContext);
	}

	if (Ar && !Ar->AtEnd())
	{
		// !AtEnd means, "found some object ref we can't load yet"; schedule retry
		if (!bRetryScheduled)
		{
			const float RetryDelaySeconds = FMath::Max(0.0f, Verse::CVarPredictsClientLoadRetryDelaySeconds.GetValueOnAnyThread());
			bRetryScheduled = true;
			PredictsHooks::CallAfterNextTick(RetryDelaySeconds, NodeID(), [WeakThis = MakeWeakObjectPtr(this)]
			{
				if (AVersePredictsClientConnection* This = WeakThis.Get())
				{
					This->bRetryScheduled = false;
					This->TryAdvancePayloadQueue();
				}
			});
		}
		return;
	}

	ApplyPendingClientUpdateTo(RepContext);
	RepContext.ClientReleaseClassPins();
	PendingClientUpdate = {};
	CurrentPayload = {};
}

void AVersePredictsClientConnection::ApplyPendingClientUpdateTo(FRepContext& RepContext)
{
	PREDICTS_LOG_SCOPE(Verbose, NodeID(), "ApplyPendingClientUpdate");

#if !UE_BUILD_SHIPPING
	TArray<FVersePredictsID> AppliedObjects;
	AppliedObjects.Reserve(PendingClientUpdate.AllPredictsVars.Num());
#endif

	for (auto& [SelfID, PendingVars] : PendingClientUpdate.AllPredictsVars)
	{
		PREDICTS_LOG_SCOPE(VeryVerbose, NodeID(), "commit fields of %ls", *DebugStr(SelfID));

		/** Listeners may apply fields themselves, for example by the frame they belong to. Built in PendingVars order, which the write loop below relies on. */
		TArray<FPredictsReceivedField, TInlineAllocator<8>> ReceivedFields;
		if (PredictsHooks::ClientHasFieldsReceivedListener())
		{
			if (UObject* Object = RepContext.FindObjectWithID(SelfID))
			{
				for (auto& [FieldName, SrcRef] : PendingVars)
				{
					ReceivedFields.Add(FPredictsReceivedField{SrcRef.Prop, SrcRef.Data});
				}
				PredictsHooks::ClientOnFieldsReceived(this, *Object, ReceivedFields, CurrentPayloadServerFrame);
			}
		}

		int32 FieldIndex = 0;
		[[maybe_unused]] bool bWroteAnyField = false;
		for (auto& [FieldName, SrcRef] : PendingVars)
		{
			check(SrcRef.IsValid());

			const bool bClaimed = ReceivedFields.IsValidIndex(FieldIndex) && ReceivedFields[FieldIndex].bClaimed;
			++FieldIndex;
			if (bClaimed)
			{
				PREDICTS_LOG(VeryVerbose, NodeID(), "`%s` applied by a listener", *FieldName);
				continue;
			}

			VersePredictsNet::FValueRef DestRef;
			RepContext.GetObjectField(SelfID, FieldName, DestRef);
			if (!DestRef.IsValid())
			{
				// `DestRef` can be invalid here if the object in question was successfully loaded
				// during `ClientTryFixupMissingManagedObjectsInPendingUpdate` but then marked as
				// garbage (eg. became irrelevant) before `ApplyPendingClientUpdate` (this function)
				// had a chance to run.
				PREDICTS_LOG(Verbose, NodeID(), "object was destroyed; skip writing fields");
				break;
			}

			PREDICTS_LOG(VeryVerbose, NodeID(), "commit `%s`", *FieldName);
			DestRef.Prop->CopyCompleteValue(DestRef.Data, SrcRef.Data);
			bWroteAnyField = true;
		}

#if !UE_BUILD_SHIPPING
		// A field a listener claimed was received too; the listener writes it itself.
		const bool bAnyClaimed = Algo::AnyOf(ReceivedFields, [](const FPredictsReceivedField& Field) { return Field.bClaimed; });
		if (bWroteAnyField || bAnyClaimed)
		{
			AppliedObjects.Add(SelfID);
		}
#endif

		for (auto& [_, SrcRef] : PendingVars)
		{
			SrcRef.Prop->DestroyValue(SrcRef.Data);
			FMemory::Free(SrcRef.Data);
			SrcRef.Data = nullptr;
		}
	}

	for (const auto& [FuncID, FuncVal] : PendingClientUpdate.PendingFuncCells)
	{
		// TODO: The server can give this function cell the slot of a function cell whose tombstone is in this same
		//       payload: TCellTable allocates the first free slot. The tombstones are applied after this loop, so
		//       this Add replaces the old function cell and its tombstone finds nothing to remove. The old ID then
		//       stays in ClientFuncIDsByContext, where ClientNumPredictsFuncsInContext counts it.
		FPredictsCell Cell{FuncVal};
		RepContext.Cells->Add(FuncID, Cell);

		if (FuncVal.Context.IsValid())
		{
			RepContext.ClientFuncIDsByContext->FindOrAdd(FuncVal.Context).Add(FuncID);
		}
	}

	for (FVersePredictsID DeadCellID : PendingClientUpdate.DeadCells)
	{
		RepContext.ClientUnlinkCell(DeadCellID);
	}

	{
		check(RepContext.ClientPostReplicationThunks);
		TArray<TFunction<void()>> Thunks = ::MoveTemp(*RepContext.ClientPostReplicationThunks);
		PREDICTS_LOG_SCOPE(Verbose, NodeID(), "running %d post-replication thunk(s)", Thunks.Num());
		for (TFunction<void()>& Thunk : Thunks)
		{
			Thunk();
		}
	}

	check(RepContext.ClientOnFuncCellsApplied);
	RepContext.ClientOnFuncCellsApplied(PendingClientUpdate.PendingFuncCells);

#if !UE_BUILD_SHIPPING
	if (VersePredictsTest::ClientOnPayloadApplied.IsBound())
	{
		VersePredictsTest::ClientOnPayloadApplied.Broadcast(VersePredictsTest::FPayloadApplied{AppliedObjects, PayloadsAppliedCount, GetWorld(), NodeID()});
	}
#endif
}

void AVersePredictsClientConnection::Server_OnClientConnectionReady_Implementation()
{
#if !WITH_ENGINE
	TGuardValue DebugNetModeGuard{TestEnv::NodeID, FVersePredictsNode::Server()};
#endif
	PredictsHooks::OnClientConnectionReady(FVersePredictsNode::Server(), this);
}

void AVersePredictsClientConnection::Client_SendRuntimeErrorReport(VersePredictsNet::FClientErrorReport&& Report)
{
	TArray<uint8> Uncompressed;
	{
		FMemoryWriter Writer{Uncompressed};
		if (!PredictsSerializeClientErrorReport(Report, Writer))
		{
			return;
		}
	}

	const int32 UncompressedSize = Uncompressed.Num();
	Server_ReportRuntimeError(UncompressedSize, LZ4Compress(Uncompressed));
}

void AVersePredictsClientConnection::Server_ReportRuntimeError_Implementation(
	int32 UncompressedSize, const TArray<uint8>& CompressedPayload)
{
	// TODO: figure out whether or not we need to do something to cap the total # of bytes we
	//       read at the socket level (before we even get here), or if the engine already has
	//       some configurable limit on client->server RPC's, beyond net.MaxConstructedPartialBunchSizeBytes.

	PREDICTS_LOG(Verbose, NodeID(),
		"got client runtime error report (CompressedSize=%d, UncompressedSize=%d)",
		CompressedPayload.Num(), UncompressedSize);


	if (UncompressedSize <= 0)
	{
		PREDICTS_LOG(Warning, NodeID(),
			"rejecting client runtime error report with invalid UncompressedSize=%d", UncompressedSize);
		return;
	}

	const int32 MaxUncompressedSize = Verse::CVarPredictsClientErrorReportMaxUncompressedSize.GetValueOnAnyThread();
	if (UncompressedSize > MaxUncompressedSize)
	{
		PREDICTS_LOG(Warning, NodeID(),
			"rejecting client runtime error report (UncompressedSize=%d, Max=%d)",
			UncompressedSize, MaxUncompressedSize);
		return;
	}

	TArray<uint8> Decompressed;
	if (!LZ4Decompress(CompressedPayload, UncompressedSize, Decompressed))
	{
		PREDICTS_LOG(Warning, NodeID(),
			"rejecting malformed compressed client runtime error report (CompressedSize=%d, UncompressedSize=%d)",
			CompressedPayload.Num(), UncompressedSize);
		return;
	}

	VersePredictsNet::FClientErrorReport Report;
	{
		FMemoryReader Reader{Decompressed};
		if (!PredictsSerializeClientErrorReport(Report, Reader) || !Reader.AtEnd())
		{
			PREDICTS_LOG(Warning, NodeID(),
				"rejecting malformed client runtime error report payload (Size=%d)", Decompressed.Num());
			return;
		}
	}

	PredictsHooks::ReportClientRuntimeError(NodeID(), GetWorld(), ::MoveTemp(Report));
}

static TArray<uint8> LZ4Compress(const TArray<uint8>& InData)
{
	const int32 SourceSize = InData.Num();
	check(SourceSize);

	const int32 MaxCompressedSize = LZ4_compressBound(SourceSize);
	TArray<uint8> CompressedData;
	CompressedData.SetNumUninitialized(MaxCompressedSize);

	const int32 CompressedSize = LZ4_compress_default(
		reinterpret_cast<const char*>(InData.GetData()),
		reinterpret_cast<char*>(CompressedData.GetData()),
		SourceSize,
		MaxCompressedSize);
	check(CompressedSize > 0);

	CompressedData.SetNum(CompressedSize, EAllowShrinking::No);
	return CompressedData;
}

static bool LZ4Decompress(const TArray<uint8>& CompressedData, int32 UncompressedSize, TArray<uint8>& OutData)
{
	if (CompressedData.IsEmpty() || UncompressedSize <= 0)
	{
		return false;
	}

	OutData.SetNumUninitialized(UncompressedSize);

	const int32 DecompressedSize = LZ4_decompress_safe(
		reinterpret_cast<const char*>(CompressedData.GetData()),
		reinterpret_cast<char*>(OutData.GetData()),
		CompressedData.Num(),
		OutData.Num());

	if (DecompressedSize != UncompressedSize)
	{
		OutData.Reset();
		return false;
	}
	return true;
}
