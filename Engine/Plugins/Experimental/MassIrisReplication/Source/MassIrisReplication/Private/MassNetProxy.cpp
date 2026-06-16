// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetProxy.h"
#include "MassNetProfile.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetProxy)

void UMassNetGenericProxy::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UMassNetGenericProxy, ReplicatedStateBuffer, Params);
}

void UMassNetGenericProxy::InitForSchema(TSharedPtr<const FMassNetReplicationProfile> InProfile, uint32 InTemplateId)
{
	check(InProfile.IsValid());

	Profile = InProfile;
	TemplateId = InTemplateId;

	const int32 SlotSize = static_cast<int32>(Profile->SlotSize);

	// Reuse existing allocation if large enough (avoids alloc churn on proxy reuse).
	if (StateBuffer.Num() < SlotSize)
	{
		StateBuffer.SetNumZeroed(SlotSize);
		PreviousStateBuffer.SetNumZeroed(SlotSize);
	}
	else
	{
		FMemory::Memzero(StateBuffer.GetData(), SlotSize);
		FMemory::Memzero(PreviousStateBuffer.GetData(), SlotSize);
	}

	// Initialize the replicated buffer to match.
	ReplicatedStateBuffer.SetNumZeroed(SlotSize);

	// Force the first post-init commit to send, independent of the buffer-zeroing above. A pooled
	// proxy reused for a fresh entity whose frame-1 bytes happen to match the previous occupant's
	// snapshot would otherwise Memcmp-equal and silently skip frame 1.
	bForceDirty = true;

	UE_LOG(LogMassIrisReplication, Verbose
		, TEXT("[Proxy] InitForSchema: SchemaId=0x%08X SlotSize=%d TemplateId=%u")
		, InProfile->SchemaId, SlotSize, InTemplateId);
}

void UMassNetGenericProxy::Reset()
{
	// Ordering invariant: Profile must be cleared BEFORE the proxy is returned to the pool /
	// freed / MarkAsGarbage'd, but AFTER the caller has called Bridge->StopReplicatingNetRefHandle.
	// If Iris still has the handle and dereferences the proxy after Reset() but before
	// deregistration completes, Profile.IsValid() returns false and GetWorldInfo /
	// GetPollFrequency return harmless defaults - safe today only because of the call-site
	// ordering. Do not reorder these clears.
	EntityHandle = FMassEntityHandle();
	ClientEntityHandle = FMassEntityHandle();
	Profile.Reset();
	// Keep buffer allocations at high-water mark -- don't deallocate.
	// But zero out replicated buffer content to avoid stale data on reuse.
	if (ReplicatedStateBuffer.Num() > 0)
	{
		FMemory::Memzero(ReplicatedStateBuffer.GetData(), ReplicatedStateBuffer.Num());
	}
	TemplateId = 0;
	TemplateConfigGuid.Invalidate();
	TemplateFlavorHash = 0;
	WorldLocation = FVector::ZeroVector;
	bStateDirty = false;
	bForceDirty = false;
	bRegisteredWithIris = false;
	EntityNetID = FMassNetworkID();
	BindingGeneration = INDEX_NONE;
	bReplicatedStateDirty = false;
	// Drop the spawn-time initial-only blob so a reused proxy never re-applies a prior entity's
	// values. Client proxies are not pooled today (created fresh per spawn), but clearing here keeps
	// Reset() complete if that ever changes.
	InitialFieldBlob.Reset();
}

void UMassNetGenericProxy::CommitStateForReplication()
{
	if (!Profile.IsValid())
	{
		return;
	}

	const uint32 SlotSize = Profile->SlotSize;
	if (SlotSize == 0)
	{
		return;
	}

	// Compare current staging buffer to previous frame's snapshot. bForceDirty short-circuits the
	// compare so the first commit after InitForSchema always sends (see bForceDirty docs) - it does
	// not depend on the buffer-zeroing in InitForSchema making the bytes differ.
	if (bForceDirty || FMemory::Memcmp(StateBuffer.GetData(), PreviousStateBuffer.GetData(), SlotSize) != 0)
	{
		bForceDirty = false;
		// State changed -- copy to the replicated UPROPERTY buffer and mark dirty for Iris push model.
		// Invariant: all three buffers (StateBuffer, PreviousStateBuffer, ReplicatedStateBuffer)
		// are sized to exactly SlotSize by InitForSchema, so SetNumUninitialized here doesn't
		// change the byte count - the "resize without byte change" path that would bypass the
		// dirty mark (Memcmp returns 0 but Num() drifted) is unreachable. If InitForSchema's
		// contract is ever relaxed, that path becomes silently broken.
		ReplicatedStateBuffer.SetNumUninitialized(static_cast<int32>(SlotSize), EAllowShrinking::No);
		FMemory::Memcpy(ReplicatedStateBuffer.GetData(), StateBuffer.GetData(), SlotSize);

		// Snapshot current state so we can detect the next change.
		FMemory::Memcpy(PreviousStateBuffer.GetData(), StateBuffer.GetData(), SlotSize);

		MARK_PROPERTY_DIRTY_FROM_NAME(UMassNetGenericProxy, ReplicatedStateBuffer, this);
		bStateDirty = true;

		UE_LOG(LogMassIrisReplication, Verbose
			, TEXT("[Proxy] CommitStateForReplication: DIRTY (SlotSize=%u) Entity=%d")
			, SlotSize, EntityHandle.Index);
	}
	else
	{
		bStateDirty = false;
	}
}
