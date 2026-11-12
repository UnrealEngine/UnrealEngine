// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "VersePredictsTypes.h"
#include "VersePredictsNetTypes.h"

#if WITH_ENGINE
#include "Net/DataReplication.h"
#else
#include "VersePredictsTesting.h"
#endif

#include "VersePredictsReplication.generated.h"

class FNetAnalyticsAggregator;

class FVersePredictsReplication
{
 public:
	explicit FVersePredictsReplication(FVersePredictsServerStats& InStats)
		: Stats(InStats)
	{
	}

	// server: schedules replication to clients
	VERSEPREDICTS_API void MarkDirty();

	VERSEPREDICTS_API void OnPlayerJoined(APlayerController* NetActor);
	VERSEPREDICTS_API void OnClientConnectionReady(AVersePredictsClientConnection* Connection);

	VERSEPREDICTS_API APlayerController* GetClientPlayer(FVersePredictsNode ClientNode);
	VERSEPREDICTS_API UNetConnection* GetClientConnection(FVersePredictsNode ClientNode);
	const TMap<uint32, FVersePredictsNode>& GetNodesByConnectionID() const { return NodeByConnectionID; }
	VERSEPREDICTS_API bool HasClients();

	template <typename FuncType>
	void ForEachReadyClient(FuncType&& Func)
	{
		for (const auto& [ClientNode, Client] : AllClients)
		{
			if (Client.IsValid() && Client.State > FClientInfo::EState::WaitForConnection)
			{
				Func(ClientNode);
			}
		}
	}

	bool IsKnownClientConnection(FVersePredictsNode NodeID);

#if !WITH_ENGINE
	void AddReferencedObjects(FReferenceCollector& Collector);
#endif

private:
	struct FClientInfo
	{
		enum class EState
		{
			WaitForConnection,
			WaitForInitialSync,
			HadInitialSync
		};

		TWeakObjectPtr<APlayerController> Player;
		TWeakObjectPtr<AVersePredictsClientConnection> Connection;
		EState State;

		bool IsValid() const { return Player.IsValid() && Connection.IsValid(); }
	};

	struct FOutgoingPayload
	{
		FVersePredictsNode Node;
		VersePredictsNet::FChunk Chunk;
		VersePredictsNet::FChunk OOBChunk;
		bool IsEmpty() const { return Chunk.Data.IsEmpty() && OOBChunk.Data.IsEmpty(); }
	};

	/** The owning server state's counters; the server state outlives this object. */
	FVersePredictsServerStats& Stats;

	TArray<FOutgoingPayload> OutgoingPayloads;
	bool bReplicating{false};
	bool bAllClientsHadInitialSync{true};
	TMap<FVersePredictsNode, FClientInfo> AllClients;
	TMap<uint32, FVersePredictsNode> NodeByConnectionID;
	VersePredictsNet::FNodeSet FreeClientIDs = [] {
		VersePredictsNet::FNodeSet S;
		S.SetAll(true);
		S.Remove(FVersePredictsNode::Server());
		return S;
	}();

#if WITH_ENGINE
	/** The game NetDriver's net analytics aggregator holding this runtime's "VersePredicts.ServerStats" data holder. A new aggregator, from a new NetDriver or from analytics re-enabled on the same one, registers again. Stays unset while the data name is disabled, so a later join retries after a config hotfix. */
	TWeakPtr<FNetAnalyticsAggregator> GameNetDriverAnalytics;
	void TryRegisterNetAnalytics(UWorld* World);
#endif

	FClientInfo* FindClientForPlayer(APlayerController*);
	void ServerReplicateToClients();
	void ServerWriteOneOutgoingPayloadChunk(FArchive&, FOutgoingPayload&);
	void ServerMakeOutgoingPayload(FOutgoingPayload&, VersePredictsNet::FReplicationContext&);
	void ServerRemoveStaleClients();
	int AllocClientID()
	{
		const FVersePredictsNode NewClient = FreeClientIDs.First();
		checkf(NewClient.IsClient(), TEXT("VersePredicts: exceeded max clients"));
		FreeClientIDs.Remove(NewClient);
		return NewClient;
	}
};

UCLASS(MinimalAPI)
class AVersePredictsClientConnection final : public AActor
{
	GENERATED_BODY()

public:
	AVersePredictsClientConnection();

	UFUNCTION(Client, Reliable)
	void Client_ReceiveDataFromServer(const TArray<uint8>& Data);

	UFUNCTION(Server, Reliable)
	void Server_ReportRuntimeError(int32 UncompressedSize, const TArray<uint8>& CompressedPayload);

	void Client_SendRuntimeErrorReport(VersePredictsNet::FClientErrorReport&& Report);

	virtual void OnRep_Owner() override;

	void Server_SetNodeID(FVersePredictsNode NodeID);
	FVersePredictsNode NodeID() const { return FVersePredictsNode{RawNodeID}; }

	TMap<FVersePredictsID, bool>* ClientObjectRelevancy{nullptr};
	/** The owning client node's counters; set and cleared with ClientObjectRelevancy. */
	FVersePredictsClientStats* ClientStats{nullptr};

	UFUNCTION()
	void OnRep_NodeID();

	void MarkStale()
	{
		ClientObjectRelevancy = nullptr;
		ClientStats = nullptr;
		State = EState::Stale;
	}

	void DebugAssertNoStagedFields(bool bExpectPendingPayload) const
	{
		checkf(PendingClientUpdate.AllPredictsVars.IsEmpty(), TEXT("Client has staged predicts fields"));

		const bool bPayloadPending = CurrentPayload.Pos < CurrentPayload.Data.Num();
		checkf(bPayloadPending == bExpectPendingPayload,
			TEXT("Unexpected pending payload state: expected %d, got %d"), bExpectPendingPayload, bPayloadPending);
	}

private:
	enum class EState
	{
		Connecting,
		Connected,
		Stale,
	};

	void TryRequestInitialSyncFromServer();
	EState State{EState::Connecting};

	UFUNCTION(Server, Reliable)
	void Server_OnClientConnectionReady();

	UPROPERTY(ReplicatedUsing=OnRep_NodeID)
	int32 RawNodeID{FVersePredictsNode::InvalidID};

	VersePredictsNet::FChunk PendingPayload;
	VersePredictsNet::FChunk PendingOOBPayload;
	VersePredictsNet::FPendingClientUpdate PendingClientUpdate;

	VersePredictsNet::FChunk CurrentPayload;
	uint64 CurrentPayloadServerFrame{0};
	TIndirectArray<TArray<uint8>> QueuedCompressedPayloads;
	bool bRetryScheduled{false};

	// reads one chunk from the archive into the given pending buffer and sets `bOutIsComplete` when the last chunk
	// has been received (data is ready to decompress). returns `false` if the chunk doesn't continue the pending one
	// or doesn't fit in the packet; the pending buffer is then left as it was.
	static bool ReadOnePayloadChunk(FArchive& NetAr, VersePredictsNet::FChunk& PendingChunk, bool& bOutIsComplete);

	// stops reading the server's data stream after data that doesn't continue it or doesn't decompress, and trips
	// the client's circuit breaker.
	void ClientHandleDataStreamDesync();

	void ClientHandleNetUpdate(FArchive* Ar);
	void TryAdvancePayloadQueue();
	void ApplyPendingClientUpdateTo(VersePredictsNet::FReplicationContext&);
	// frees the field values staged for a payload that will never be applied.
	void DiscardPendingClientUpdate();
	virtual void BeginDestroy() override;

#if WITH_ENGINE
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
#endif

#if !UE_BUILD_SHIPPING
	friend FVersePredictsReplication;

	// Payload index passed to the VersePredictsTest::ServerOnPayloadBuilt delegate. Counts payloads with a main chunk, as the client does.
	int32 PayloadsBuiltCount{0};
	// Payload index passed to the VersePredictsTest::ClientOnPayloadApplied delegate. Counts payloads with a main chunk, as the server does.
	int32 PayloadsAppliedCount{0};
#endif
};
