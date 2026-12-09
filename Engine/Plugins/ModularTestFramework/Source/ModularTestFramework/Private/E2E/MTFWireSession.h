// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Containers/Map.h"
#include "E2E/MTFStateChannels.h"
#include "E2E/MTFWireMessages.h"
#include "E2E/MTFWireReply.h"
#include "HAL/CriticalSection.h"
#include "IMessageContext.h"
#include "MessageEndpoint.h"
#include "Misc/Optional.h"

struct FMTFHandshakeEntry;
struct FMTFHandshakeResponse;
struct FMTFOpDispatchByHash;
struct FMTFOpInvocation;
struct FMTFOpDeferred;
struct FMTFOpReply;
struct FMTFWorkerAdvertisement;
struct FMTFWorkerLivenessPing;
struct FMTFWorkerStatePush;
struct FAutomationWorkerFindWorkersResponse;
struct FMTFWorkerCensusPong;
struct FMTFDiscoveredWorker;

// Schedule and repeat stamps of the active scopes on the dispatching thread. A pending op keeps them: a resend carries them too, or a lost first dispatch would lose them.
struct FDispatchStamps
{
	int64 RunAtFrame = 0;
	int32 RunAfterFrames = 0;
	bool bRepeatUntilTrue = false;
	double RepeatTimeoutSeconds = 0.0;
	double DeferDeadlineSeconds = 0.0;
};

class FMTFWireSession
{
public:
	FMTFWireSession();
	~FMTFWireSession();

	void Start(const FGuid& InSessionGuid);
	void Stop();

	// Returns false on timeout.
	bool ResolveWorker(FName RoleTag, double TimeoutSeconds, FMessageAddress& OutAddress);

	bool HasWorkerAdvertised(FName RoleTag) const;

	// Time since the last state advertisement. Returns TNumericLimits<double>::Max() when never advertised.
	double SecondsSinceLastAdvertisement(FName RoleTag) const;

	// Used by IsWorkerLive so a GT-starved worker still reads as alive. Returns TNumericLimits<double>::Max() when no signal seen.
	double SecondsSinceLastLivenessSignal(FName RoleTag) const;

	// SilentTimeoutSeconds bounds worker SILENCE, not wall time: the liveness ping thread keeps the wait open; only a worker silent for the full window fails.
	// CheckWorkerDeathReason is polled each wait slice; a set result aborts the wait immediately with that reason.
	bool ExecuteHandshake(const FMessageAddress& Worker, FName RoleTag, const TArray<FMTFHandshakeEntry>& Expected, double SilentTimeoutSeconds, FString& OutError, TFunctionRef<TOptional<FString>()> CheckWorkerDeathReason);

	TFuture<FMTFOpReplyResult> DispatchOp(const FMessageAddress& Worker, FName HandlerClass, FName FunctionName, TArray<uint8> MarshalledArgs);

	TFuture<FMTFOpReplyResult> DispatchOpByHash(const FMessageAddress& Worker, uint64 OpHash, bool bServerSide, TArray<uint8> MarshalledArgs);

	void SendShutdown(const FMessageAddress& Worker);

	void SendReset(const FMessageAddress& Worker);

	void SendDisconnectFromServer(const FMessageAddress& Worker);

	// Empty until server worker advertises listen address.
	bool TryGetWorkerListenAddress(FName RoleTag, FString& OutAddress) const;

	// True once client worker advertised ServerConnection at USOCK_Open after travel.
	bool IsWorkerGameNetConnected(FName RoleTag) const;

	// Non-empty when client worker reports SetClientTravel failure.
	bool TryGetWorkerConnectError(FName RoleTag, FString& OutError) const;

	// True iff the role's most recent advertisement reported bConfigured=true.
	bool IsRoleConfigured(FName RoleTag) const;
	bool IsRoleSettled(FName RoleTag) const;

	// True only while a live role's own advertisement says so: dispatch already requires every role to have advertised, and a cleared or dead role must not hold it.
	bool AreRoleCompanionsPending(FName RoleTag) const;

	// True iff the role's most recent advertisement reported its session emptied since the last travel.
	bool IsServerSessionEmptied(FName RoleTag) const;

	// True iff the role's most recent advertisement reported its required map absent from the worker's content; OutMissing names what was missing.
	bool IsRoleContentUnavailable(FName RoleTag, FString& OutMissing) const;

	// False when the role has not yet advertised a live world.
	bool TryGetWorkerCurrentWorld(FName RoleTag, FString& OutMapName, FString& OutGameModePath) const;

	// Drops the role's cached wire state so init paths fail fast instead of trusting a dead worker's last advertisement; a non-default KilledAddr is parked in RejectedSenders to drop its in-flight ads.
	void ClearAdvertisedWorker(FName RoleTag, const FMessageAddress& KilledAddr = FMessageAddress());

	// Kill variant for when a live same-role worker survives: parks KilledAddr but clears the role's cached state only if KilledAddr is the advertised one.
	void RejectKilledWorker(FName RoleTag, const FMessageAddress& KilledAddr);

	// Pool calls this alongside SendReset so the connect gate trusts the worker's post-Reset advertisement, not pre-Reset state from a prior suite's ServerTravel.
	void ClearWorkerGameNetConnected(FName RoleTag);

	// Pool calls this alongside SendReset: a stale configured-true cache lets backend init finalize against a still-Resetting slot whose re-Configure was never dispatched.
	void ClearWorkerConfigured(FName RoleTag);

	// Pool clears this when dispatching a fresh Configure: a stale content-unavailable cache from a prior suite would otherwise skip the next suite on a reused slot.
	void ClearWorkerContentUnavailable(FName RoleTag);

	// Pool calls this when a claimed worker's process exits mid-op: abandons its pending ops with Reason and refuses any further dispatch to this exact address until a new claim advertises a new one.
	void AbandonPendingOpsForDeadWorker(const FMessageAddress& Worker, const FString& Reason);

	// State channels (MTFStateChannels.h). Any thread. Keeps states per worker and channel in sequence order and drops sequences already drained.
	void AddStatePushes(const FMessageAddress& Worker, TArray<FMTFStatePushPayload>&& States);

	// Any thread. A push message of Worker (states or keep-alive, also one fetched from the worker's history): records its MessageSequence, adds its states unless it is a replay
	// and refreshes the age of all the worker's channels (not for bRepaired, a fetched message: its data is old). A MessageSequence that jumps, or a keep-alive ahead of the last message, is a gap.
	void AddStatePushMessage(const FMessageAddress& Worker, FMTFWorkerStatePush&& Message, bool bRepaired = false);

	// Any thread. Reply snapshots of Worker taken after its push message AfterMessageSequence: added at once if that message arrived, else held until it arrives (or is repaired or skipped),
	// so an older pushed snapshot is never dropped behind these. Dropped with ClearStatePushBuffers. Refreshes the age of all the worker's channels: the reply snapshot delayed the worker's keep-alive.
	void AddReplyStatePushes(const FMessageAddress& Worker, int64 AfterMessageSequence, TArray<FMTFStatePushPayload>&& States);

	// Any thread. A reply without states names the worker's last push message like a keep-alive: one that did not arrive is a gap.
	void NoteStatePushKeepAlive(const FMessageAddress& Worker, int64 MessageSequence);

	// Any thread. Every push message of Worker proves its push stream is alive: refreshes the age of all its channels.
	void NoteStatePushStreamAlive(const FMessageAddress& Worker);

	// Moves the states received for Channel into OutStates and returns how many. While a message of Worker is missing, drains nothing for any channel (they stay frame-consistent); once it is missing
	// for longer than FMTFStatePushStreamTracker::GapRepairSeconds, sets bOutStaleGap, or with bSkipStaleGap counts the missing messages and skips past them.
	int32 DrainStatePushes(const FMessageAddress& Worker, FName Channel, TArray<FMTFStatePushPayload>& OutStates, bool bSkipStaleGap, bool& bOutStaleGap);

	// The newest push message of Worker such that it and every one before it arrived; 0 before the first. The worker's history is fetched after it.
	int64 GetLastContiguousStatePushMessageSequence(const FMessageAddress& Worker) const;

	// Test end: drops every received state of every worker and settles the messages known so far, so the next test never sees the previous test's states. Workers keep counting.
	// Each channel keeps its highest sequence as a floor, so a push of the old test that arrives later is dropped too.
	void ClearStatePushBuffers();

	// Test end: fails every pending op the worker deferred (it may hold the reply past the test), so its extra wait does not stretch the next test's op waits.
	void AbandonDeferredPendingOps(const FString& Reason);

	// 0 before the first received state.
	int64 GetLatestStatePushSequence(const FMessageAddress& Worker, FName Channel) const;

	// WorkerFrame of the newest received state of Channel (drained or not); 0 before the first received state.
	int64 GetLatestStatePushWorkerFrame(const FMessageAddress& Worker, FName Channel) const;

	// Seconds since a state or any push message of the worker arrived. TNumericLimits<double>::Max() before the first received state.
	double SecondsSinceStatePush(const FMessageAddress& Worker, FName Channel) const;

	void SendConnectToServer(const FMessageAddress& Worker, const FString& ServerURL);

	void SendConfigure(const FMessageAddress& Worker, const FString& MapURL, const TArray<FString>& CompanionPlugins, const TMap<FString, FString>& CVarOverrides);

	void SendConfigure(const FMessageAddress& Worker, const FString& MapURL, const TArray<FString>& CompanionPlugins, const TMap<FString, FString>& CVarOverrides, const FMTFOpInvocation& InitOp, const FMTFOpInvocation& CleanupOp, bool bRecycleSessionInPlace);

	// Broadcasts FMTFWorkerBootstrap (Network scope); workers named in InstanceRoles (keyed by instance id) wake under their assigned role, mount Companions, and advertise.
	void BroadcastWorkerBootstrap(const FGuid& InSessionGuid, const TArray<FString>& Companions, const TMap<FGuid, FName>& InstanceRoles);

	// Censuses in-session workers via FAutomation FindWorkers unioned with a doorbell ping; responders land in GetDiscoveredWorkers for role assignment. bResetDiscovered clears prior responders: true for the initial census, false to re-ping and accumulate.
	void RequestWorkerCensus(bool bResetDiscovered);
	TArray<FMTFDiscoveredWorker> GetDiscoveredWorkers() const;

#if !UE_BUILD_SHIPPING
	// Test seam: marks the role configured so a pure-pool recycle test can reach the Configure-time Reset path without a live worker advertisement.
	void SetRoleConfiguredForTest(FName RoleTag, bool bConfigured);

	// Test seam: marks the role game-net connected so a pure-pool recycle test can reach the Configure-time leave-session path without a live worker advertisement.
	void SetRoleGameNetConnectedForTest(FName RoleTag, bool bConnected);

	// Test seam: stamps the role's advertisement clock so a pure-pool test can satisfy the pool's post-Reset and post-Disconnect freshness fences without a live worker.
	void MarkRoleAdvertisedForTest(FName RoleTag);

	// Test seam: a reply of a pending op, with one state and bWorkerHasStateChannels, from a sender in RejectedSenders. Returns whether it noted a worker state channel push.
	bool InjectRejectedSenderOpReplyForTest();
#endif

private:
	void HandleHandshakeResponse(const FMTFHandshakeResponse& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleOpReply(const FMTFOpReply& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void ProcessOpReply(const FMTFOpReply& Msg, const FMessageAddress& Sender);

	// Bus thread: the worker holds the op's reply (deferred reply or frame schedule); stops resends for it and extends the controller wait.
	void HandleOpDeferred(const FMTFOpDeferred& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	// Publishes the longest extra wait of the deferred pending ops for the reply wait. Call under PendingLock after PendingOps changed.
	void UpdateDeferExtraLocked();
	void HandleWorkerAdvertisement(const FMTFWorkerAdvertisement& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleWorkerLivenessPing(const FMTFWorkerLivenessPing& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleWorkerStatePush(const FMTFWorkerStatePush& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleFindWorkersResponse(const FAutomationWorkerFindWorkersResponse& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleCensusPong(const FMTFWorkerCensusPong& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	// Dedups census responders by instance id under AdvertisedLock; a pong's role/server info upgrades an entry a FindWorkers response created.
	void RecordDiscoveredWorker(const FGuid& InstanceId, FName WokenRoleTag, bool bDedicatedServer);

	// Resends any pending op unacked past the resend interval (UDP is single-shot). Driven from bus-thread ping/advertisement handlers because the game thread blocks inside sync op waits; worker dedup makes re-delivery safe.
	void ResendStalePendingOps();

	// Fails any pending op targeting the worker with Reason so abandoned entries stop resending once the worker's dedup cache is gone. Not for confirmed worker death - use AbandonPendingOpsForDeadWorker so future dispatches to this address are refused too.
	void AbandonPendingOpsForWorker(const FMessageAddress& Worker, const FString& Reason);

	void AbandonPendingOpsForWorkerInternal(const FMessageAddress& Worker, const FString& Reason, bool bWorkerConfirmedDead);

	// A dispatched op awaiting its reply; carries the original datagram fields for unacked resend under the same CorrelationId.
	struct FPendingOpRecord
	{
		TPromise<FMTFOpReplyResult> Promise;
		FMessageAddress Worker;
		bool bByHash = false;
		FName HandlerClass;
		FName FunctionName;
		int64 OpHash = 0;
		bool bServerSide = false;
		TArray<uint8> MarshalledArgs;
		double FirstSendSeconds = 0.0;
		double LastSendSeconds = 0.0;
		int32 ResendCount = 0;

		FDispatchStamps Stamps;

		// The worker acked the op as deferred: resends stop, and the controller waits DeferExtraSeconds longer.
		bool bDeferred = false;
		double DeferExtraSeconds = 0.0;
	};

	FGuid SessionGuid;
	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> Endpoint;

	FCriticalSection PendingLock;
	// Never reset: worker-side op dedup keys on correlation id alone, so monotonicity across the pool's whole life is what prevents a new op from matching a stale cache entry.
	int32 CorrelationCounter = 0;
	TMap<int32, FPendingOpRecord> PendingOps;

	// Single outstanding handshake at a time. Heap-owned so the handler writes into a stable
	// address even if ExecuteHandshake returns early on timeout.
	TUniquePtr<TPromise<bool>> HandshakePromise;
	FString                    HandshakeError;
	// Responses carry no role tag, so a late or resent response from a prior role's handshake is filtered by sender.
	FMessageAddress            HandshakeWorkerAddr;

	mutable FCriticalSection AdvertisedLock;
	TMap<FName, FMessageAddress> AdvertisedWorkers;
	// Advances only on FMTFWorkerAdvertisement.
	TMap<FName, double> LastAdvertisementTime;
	// Advances only on FMTFWorkerLivenessPing.
	TMap<FName, double> LastLivenessPingTime;
	// Server worker only.
	TMap<FName, FString> WorkerListenAddresses;
	// Client worker only.
	TMap<FName, bool> WorkerGameNetConnected;
	// SetClientTravel failures.
	TMap<FName, FString> WorkerConnectErrors;
	// Tracks the most-recently-advertised bConfigured per role. False until the worker processes FMTFWorkerConfigure (or boot, when -MTF.E2EWorker.WaitForConfig is absent).
	TMap<FName, bool> WorkerConfigured;
	// In-session workers that answered the census (doorbell pong or FindWorkers response), arrival order, deduped by instance id; the controller assigns roles from these.
	TArray<FMTFDiscoveredWorker> DiscoveredWorkers;
	// Most-recently-advertised bSettled per role.
	TMap<FName, bool> WorkerSettled;
	// Most-recently-advertised bCompanionsPending per role; cleared with the rest of a role's wire state when its worker goes away.
	TMap<FName, bool> WorkerCompanionsPending;
	// Server worker only: most-recently-advertised session-emptied flag + live world identity.
	TMap<FName, bool> WorkerSessionEmptied;
	TMap<FName, FString> WorkerCurrentMapNames;
	TMap<FName, FString> WorkerCurrentGameModePaths;
	// Server worker only: most-recently-advertised content-unavailable flag + the missing-map description.
	TMap<FName, bool> WorkerContentUnavailable;
	TMap<FName, FString> WorkerMissingContent;
	// Killed workers' addresses; a dying worker's queued ad must not repopulate the maps. Never cleared - bounded by kills per session.
	TSet<FMessageAddress> RejectedSenders;

	// Confirmed-dead worker addresses and their classification text; DispatchOp/DispatchOpByHash refuse to send here instead of resending into the void. Never cleared, same as RejectedSenders - a respawned worker advertises a new address.
	TMap<FMessageAddress, FString> DeadWorkerAddresses;

	// Never taken before AdvertisedLock; ClearAdvertisedWorker takes it inside AdvertisedLock.
	mutable FCriticalSection StateLock;
	TMap<FMessageAddress, TMap<FName, FMTFStatePushBuffer>> StatePushBuffers;
	TMap<FMessageAddress, FMTFStatePushStreamTracker> StatePushStreams;
};
