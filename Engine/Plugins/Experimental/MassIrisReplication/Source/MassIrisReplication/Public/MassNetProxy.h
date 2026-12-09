// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassNetProfile.h"
#include "Containers/ArrayView.h"
#include "MassCommonTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/EntityHandle.h"
#include "Misc/Guid.h"
#include "Net/Core/PushModel/PushModelMacros.h"
#include "MassNetProxy.generated.h"

#define UE_API MASSIRISREPLICATION_API

/**
 * Generic proxy UObject for Approach 1 (proxy-per-entity).
 * Holds a flat staging buffer whose layout is defined by the auto-generated profile.
 * Uses Iris push-based dirtiness: the sync processor copies entity fragment data into
 * StateBuffer, then CommitStateForReplication() compares against PreviousStateBuffer
 * and, if changed, copies into the UPROPERTY(Replicated) ReplicatedStateBuffer and
 * marks it dirty via MARK_PROPERTY_DIRTY_FROM_NAME. Iris then replicates the
 * TArray<uint8> to clients without polling.
 *
 * Pooled and reused. The subsystem owns the pool array (UPROPERTY) for GC safety.
 *
 * LIFETIME: allocation is via NewObject<UMassNetGenericProxy>(NetSubsystem) so the GC root
 * is the subsystem. Free is split: server pool entries are released back to the pool via
 * UMassNetDeregistrationObserver (per-entity) or by Deinitialize (bulk teardown - also
 * calls StopReplicatingNetObject so Iris doesn't keep dangling handles). Client-side
 * proxies created in UMassNetObjectFactory::InstantiateReplicatedObjectFromHeader are not
 * pool-managed; they call MarkAsGarbage in DetachedFromReplication. If detach never fires
 * (factory teardown during seamless travel), they stay rooted to the subsystem outer until
 * Deinitialize sweeps ClientProxies. This is intentional - Iris owns the steady-state
 * lifecycle, the subsystem is the safety-net for teardown-ordering windows.
 *
 * SCALABILITY: Approach 1 creates O(N) UObjects where N = replicated entity count.
 * Each proxy gets its own Iris net ref handle. For large crowds (10K+), this creates
 * significant overhead in Iris's per-object bookkeeping (handle table, spatial filter,
 * polling). Approach 2 (SpatialCell) is designed to amortize this to O(N/K) where
 * K = entities per cell, but is not yet implemented.
 */
// Within= can only name one outer class. Pool proxies have UMassNetServerSubsystem as
// outer and client-spawned proxies have UMassNetClientSubsystem - so the
// "subsystem-as-outer" convention is enforced by call-site discipline. Every
// NewObject<UMassNetGenericProxy>(...) site must pass one of those two subsystems as
// Outer; lifetime / GC rooting depends on that.
UCLASS(Transient, MinimalAPI)
class UMassNetGenericProxy : public UObject
{
	GENERATED_BODY()
	REPLICATED_BASE_CLASS(UMassNetGenericProxy)

public:
	virtual bool IsSupportedForNetworking() const override
	{
		return true;
	}
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Initialize the proxy for a given schema. Called when allocated from pool. */
	UE_API void InitForSchema(TSharedPtr<const FMassNetReplicationProfile> InProfile, uint32 InTemplateId);

	/** Reset for return to pool. */
	UE_API void Reset();

	/**
	 * Called by the server sync processor after writing entity fragment data into StateBuffer.
	 * Compares against PreviousStateBuffer and, if changed, copies into ReplicatedStateBuffer
	 * and marks the property dirty for Iris push-based replication.
	 */
	UE_API void CommitStateForReplication();

	// - Replicated state -

	/** The buffer Iris actually replicates. Server writes via CommitStateForReplication(), Iris sends, client receives. */
	UPROPERTY(ReplicatedUsing=OnRep_ReplicatedStateBuffer)
	TArray<uint8> ReplicatedStateBuffer;

	UFUNCTION()
	void OnRep_ReplicatedStateBuffer()
	{
		bReplicatedStateDirty = true;
	}

	/** Set by OnRep when Iris delivers new data. Cleared by TickClientProxies after applying. */
	bool bReplicatedStateDirty = false;

	/** Object references from the profile's ObjectRefFields, in profile order. */
	UPROPERTY(ReplicatedUsing=OnRep_ReplicatedObjectRefs)
	TArray<TObjectPtr<const UObject>> ReplicatedObjectRefs;

	UFUNCTION()
	void OnRep_ReplicatedObjectRefs()
	{
		bReplicatedObjectRefsDirty = true;
	}

	/** Set by OnRep_ReplicatedObjectRefs. Cleared by TickClientProxies after applying. */
	bool bReplicatedObjectRefsDirty = false;

	/** Server side. Marks the reference array dirty only when the value changes. */
	UE_API void WriteObjectRef(int32 Slot, const UObject* Object);

	/**
	 * Server side. Writes the references of each profile fragment holding them, in profile order.
	 * Null fragment data means the fragment is absent, and its slots are cleared.
	 */
	UE_API void WriteObjectRefs(TConstArrayView<TPair<const FMassNetFragmentFieldDesc*, const uint8*>> ObjectRefFragments);

	// - Non-replicated state -

	/** The Mass entity this proxy represents (server only, not replicated). */
	FMassEntityHandle EntityHandle;

	/** Client-side Mass entity handle. Only valid on clients. */
	FMassEntityHandle ClientEntityHandle;

	/** True from registration with UMassNetClientSubsystem until the client entity exists or the proxy
	 *  unregisters. Lets a retry pass skip proxies that left the queue while it was running. */
	bool bClientCreationPending = false;

	/** The auto-generated profile describing the staging buffer layout. */
	TSharedPtr<const FMassNetReplicationProfile> Profile;

	/** Server-side staging buffer. The sync processor writes entity fragment data here each frame. */
	TArray<uint8> StateBuffer;

	/** Previous frame's state for dirty detection in CommitStateForReplication(). */
	TArray<uint8> PreviousStateBuffer;

	/** Template ID for client-side creation header. */
	uint32 TemplateId = 0;

	/**
	 * Raw components of FMassEntityTemplateID for client-side template-based entity spawning.
	 * Set by the registration processor from FMassNetSchemaFragment, serialized in the
	 * creation header, and used on the client to reconstruct the FMassEntityTemplateID
	 * for UMassSpawnerSubsystem::SpawnEntities.
	 */
	FGuid TemplateConfigGuid;
	uint32 TemplateFlavorHash = 0;

	/** World location for Iris spatial filter (updated by sync processor). */
	FVector WorldLocation = FVector::ZeroVector;

	/** Per-trait Iris replication policy snapshot. Populated by the registration processor
	 *  from FMassNetSchemaFragment::ReplicationConfig at proxy-allocation time. */
	FMassNetReplicationConfig ReplicationConfig;

	/** Whether state changed on the last CommitStateForReplication() call. */
	bool bStateDirty = false;

	/**
	 * Forces the next CommitStateForReplication() to mark the replicated buffer dirty even when
	 * the staging bytes match PreviousStateBuffer. Set by InitForSchema so a pooled proxy reused
	 * for a fresh entity always sends frame 1, rather than relying on InitForSchema re-zeroing
	 * PreviousStateBuffer to make the first Memcmp differ. Cleared after the first commit.
	 */
	bool bForceDirty = false;

	/**
	 * True between a successful StartReplicatingRootObject and the next Reset(). Lets the subsystem
	 * stop Iris replication for exactly the proxies it actually registered - pool free-list slots
	 * were Reset() and never registered - and lets FreeProxy stop replication before a slot is
	 * recycled. Set by UMassNetRegistrationProcessor; cleared by Reset(). Server-side only.
	 */
	bool bRegisteredWithIris = false;

	/** Server entity's NetID - carried in creation header for client-side actor binding. */
	FMassNetworkID EntityNetID;

	/** Initial-only field bytes from the creation header, applied once at spawn. Client-only. */
	TArray<uint8> InitialFieldBlob;

	/** Per-client monotonically-increasing counter assigned at the moment this proxy was
	 *  bound to its NetID. Purely a log-readability aid - the staleness gate on UnbindNetID
	 *  matches the proxy's ClientEntityHandle, not this counter. NOT replicated. */
	int32 BindingGeneration = INDEX_NONE;

};

#undef UE_API
