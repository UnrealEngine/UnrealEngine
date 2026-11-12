// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/NumericLimits.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Misc/AssertionMacros.h"
#include "UObject/WeakObjectPtr.h"
#include "GameFramework/Actor.h"
#include "Cadence/CadenceNetInput.h"
#include "CadenceClientManager.generated.h"

class UNetConnection;
class APlayerController;
class UInputAction;
class UWorld;

namespace UE::Cadence
{
	/** Wire protocol of the server config handshake and the input RPCs; a client engages only when the server announces the same value. */
	inline constexpr int32 ProtocolVersion = 5;
}

/** S->C: the server has processed SourcePlayerId's input up to ServerFrame, so a frame at or before it with no fanned-out entry was idle. */
USTRUCT()
struct FCadenceInputHeartbeat
{
	GENERATED_BODY()

	UPROPERTY()
	int32 SourcePlayerId = INDEX_NONE;

	UPROPERTY()
	uint32 ServerFrame = 0;

	/** Forwarded owner input (cadence.Input.ScheduleOwnerInput): the newest owner frame the server accepted for this source, 0 when none; a held level is known held through it, since a change would have been forwarded. */
	UPROPERTY()
	uint32 AcceptedFrame = 0;
};

/** Per-connection home for Cadence tick offset and dilation (moved from APlayerController because offset/dilation are per connection, not per controller); server-spawned, owner-scoped so split-screen dedups; only exists when cadence.Enable is set. */
UCLASS(MinimalAPI, NotPlaceable, Transient)
class ACadenceClientManager : public AActor
{
	GENERATED_BODY()

public:
	CADENCE_API ACadenceClientManager();

	/** Server-side: the parent UNetConnection this manager serves (used for relevancy + dedup). */
	CADENCE_API void SetOwningConnection(UNetConnection* InConnection);
	CADENCE_API UNetConnection* GetOwningConnection() const;

	//~ Begin AActor interface
	CADENCE_API virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;
	CADENCE_API virtual void BeginPlay() override;
	CADENCE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	CADENCE_API virtual void Tick(float DeltaSeconds) override;
	CADENCE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~ End AActor interface

	/** Per-connection tick-offset handshake: frames passed as ints (not FAsyncPhysicsTimestamp) to keep header light. */

	/** Client -> server: report the client's latest predicted server frame and its local frame. */
	UFUNCTION(Server, Unreliable, WithValidation)
	CADENCE_API void ServerCadenceSendLatestTimestamp(int32 ClientServerFrame, int32 ClientLocalFrame);

	/** Server -> client: deliver the corrected server frame for the client's local frame; client derives the offset. */
	UFUNCTION(Client, Reliable)
	CADENCE_API void ClientCadenceSetupTimestamp(int32 ServerFrame, int32 LocalFrame);

	/** Server -> client: deliver the time dilation that keeps the client's offset in sync. */
	UFUNCTION(Client, Unreliable)
	CADENCE_API void ClientCadenceAckTimeDilation(float TimeDilation, int32 ServerFrame);

	/** Server -> client: the server's Cadence config; a client world engages only after receiving it, sizes its history for HistoryDepthSeconds, and a changed rate takes effect when the client's server frame reaches EffectiveServerFrame. */
	UFUNCTION(Client, Reliable)
	CADENCE_API void ClientCadenceConfig(int32 InProtocolVersion, double FixedDeltaTime, double HistoryDepthSeconds, int32 EffectiveServerFrame);

	/** Server: per-connection offset (ClientLocalFrame + Offset == ServerFrame) derived from handshake; false until handshake completes; used by input-replication ingest to map client-tagged frames. */
	CADENCE_API bool GetServerFrameOffset(int32& OutOffset) const;

	/** Unreliable, self-healing batch C->S input for SourcePlayerId, every action's window in one RPC: frame-stamp bound-check rejects poisoned stamps before landing; SourcePlayerId on wire (not redundant: one manager serves whole connection, so split-screen must attribute per-player not per-controller); server validates against sending connection's own players. */
	UFUNCTION(Server, Unreliable, WithValidation)
	CADENCE_API void ServerReceiveCadenceInput(int32 SourcePlayerId, const FCadenceNetInputBatch& Batch);

	/** Resolves SourcePlayerId to PlayerController on this connection: walks owning controller then connection's child connections (deliberately connection not world, so claims for other connections are unreachable not rejected); an unassigned id resolves to owning controller. */
	CADENCE_API APlayerController* ResolveOwnedPlayerController(int32 SourcePlayerId) const;

	/** Unreliable S->C batch of the input the server APPLIED for SourcePlayerId (the owner's echo if own player): mirror of ServerReceiveCadenceInput, owner-scoped so server calls each connection's manager to fan input out. */
	UFUNCTION(Client, Unreliable)
	CADENCE_API void ClientReceiveCadenceInput(int32 SourcePlayerId, const FCadenceNetInputBatch& Batch);

	/** The actions the server applies, as replicated to this connection. */
	const FCadenceInputSubscriptionArray& GetInputSubscriptions() const
	{
		return InputSubscriptions;
	}

	/** Server: subscribe this connection to Action. */
	CADENCE_API void ServerAddInputSubscription(const UInputAction* Action, ETriggerEvent TriggerEventMask);

	/** Name every window's action by its subscription ID on this connection where it has one; call per connection before sending. Server: an item added after NotAddedAfterSeconds (world real time) keeps its object reference, as the client may not have it yet. */
	CADENCE_API void FillSubscriptionIds(FCadenceNetInputBatch& Batch, double NotAddedAfterSeconds = TNumericLimits<double>::Max()) const;

	/** The action a received window names, by subscription ID or object reference; null when neither resolves. */
	CADENCE_API const UInputAction* ResolveWindowAction(const FCadenceNetInputActionWindow& Window) const;

	/** Unreliable S->C per sub-tick: every source's newest processed server frame, so an observer stops holding input the server stopped applying even when the idle entries were lost. */
	UFUNCTION(Client, Unreliable)
	CADENCE_API void ClientReceiveCadenceInputHeartbeat(const TArray<FCadenceInputHeartbeat>& Heartbeats);

	/** Unreliable S->C authoritative state of a tracked object at ServerFrame, in the source's own space: per frame to an autonomous actor's owner (no FRepMovement), as a periodic keyframe of tracked entities to every connection. */
	UFUNCTION(Client, Unreliable)
	CADENCE_API void ClientReceiveCadenceState(UObject* Object, FVector Location, FQuat Rotation, FVector Scale, int32 ServerFrame);

private:
	void CadenceUpdateServerTickOffset();

	UPROPERTY(Replicated)
	FCadenceInputSubscriptionArray InputSubscriptions;

	/** Server: the newest step (variable frame) or frame (fixed tick) it had produced when it last published its progress, the full 64-bit count; the client's state cache dates silence by it when nothing else arrives. */
	UPROPERTY(ReplicatedUsing = OnRep_ServerProgressFrame)
	uint64 ServerProgressFrame = 0;
	float ServerProgressCountdown = 0.0f;

	UFUNCTION()
	void OnRep_ServerProgressFrame();

	/** Server: ServerProgressFrame every cadence.Progress.PublishIntervalTime, read before this frame's steps so it never claims a state not yet produced. */
	void ServerPublishProgress(float DeltaSeconds);

	/** Server: bound-check, sanitise and land one received action window. */
	void ServerReceiveInputWindow(APlayerController* PC, int32 SourcePlayerId, const UInputAction* Action, const TArray<FCadenceNetInputEntry>& Entries);

	/** Every player controller of this manager's connection, split-screen children included; on a client these are the local controllers. */
	void GetConnectionPlayerControllers(TArray<APlayerController*>& OutControllers) const;

	int32 GetCadenceLocalFrame() const;

	/** Parent connection this manager is relevant to. Server-authoritative bookkeeping (not replicated). */
	TWeakObjectPtr<UNetConnection> OwningConnection;

	/** Tick-offset handshake state, per connection. */
	int32 NetworkPhysicsTickOffset = 0;
	bool bNetworkPhysicsTickOffsetAssigned = false;
	double NetworkPhysicsTickOffsetLastAssignedTime = 0.0;
	float TickOffsetSyncCountdown = 0.0f;
	float NetworkPhysicsTickOffsetDesyncAccumulatedTime = 0.0f;

	/** Server: when the last snap correction was sent; rate-limits the RELIABLE Client RPC that the UNRELIABLE Server RPC could otherwise trigger on every call. */
	float LastTimestampSnapTime = 0.0f;
	bool bTimestampSnapSent = false;

	/** Server: per-connection frame offset for input replication (ClientLocalFrame + Offset == ServerFrame). */
	int32 ServerFrameOffset = 0;
	bool bServerFrameOffsetAssigned = false;

	/** Client: dropped state pushes whose object did not resolve (not yet, or not at all, replicated to this connection); an unreliable RPC with an unmapped reference executes with null instead of waiting. */
	int32 UnresolvedStateReceiveCount = 0;
};
