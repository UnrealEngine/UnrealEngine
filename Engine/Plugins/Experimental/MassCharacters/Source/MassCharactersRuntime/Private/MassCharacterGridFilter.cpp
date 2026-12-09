// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterGridFilter.h"
#include "MassCharacterSubsystem.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectGridFilter.h"
#include "Iris/Core/IrisProfiler.h"
#include "Iris/ReplicationSystem/InternalNetRefIndexManager.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Core/NetBitArray.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"

const FName UMassCharacterGridFilter::Name("MassCharacterGrid");

void UMassCharacterGridFilter::SetReplicatedToConnection(UE::Net::FNetRefHandle RefHandle, uint32 ConnectionId, bool bIsReplicated)
{
	if (ConnectionId >= static_cast<uint32>(PerConnectionReplicationInfo.Num()))
	{
		ensureMsgf(false, TEXT("UMassCharacterGridFilter::SetReplicatedToConnection received invalid ConnectionId:%u | Max:%u"),
			ConnectionId, PerConnectionReplicationInfo.Num());
		return;
	}
	FPerConnectionReplicationInfo& ConnectionReplicationInfo = PerConnectionReplicationInfo[ConnectionId];

	const uint32 ObjectIndex = GetObjectIndex(RefHandle);

	// Updates are queued earlier in the frame and applied here, after Iris may already have removed
	// the object from this filter. A bit set for an index this filter no longer owns would carry over
	// to whichever object is added at that index next.
	if (!IsObjectFiltered(ObjectIndex))
	{
		return;
	}

	if (ObjectIndex >= ConnectionReplicationInfo.ReplicatedObjects.GetNumBits())
	{
		ensureMsgf(false,
			TEXT("UMassCharacterGridFilter::SetReplicatedToConnection. ObjectIndex=%u is greater than numbits available (%u) for ConnectionId=%u"),
			ObjectIndex, ConnectionReplicationInfo.ReplicatedObjects.GetNumBits(), ConnectionId);
		return;
	}

	// An always-replicated object is only distance-culled, whatever later per-connection updates ask.
	if (!bIsReplicated && ObjectIndex < AlwaysReplicatedObjects.GetNumBits() && AlwaysReplicatedObjects.GetBit(ObjectIndex))
	{
		return;
	}

	ConnectionReplicationInfo.ReplicatedObjects.SetBitValue(ObjectIndex, bIsReplicated);
}

void UMassCharacterGridFilter::SetAlwaysReplicated(UE::Net::FNetRefHandle RefHandle)
{
	const UE::Net::FInternalNetRefIndex ObjectIndex = GetObjectIndex(RefHandle);

	// The handle was queued earlier and its object may have left this filter since.
	if (!IsObjectFiltered(ObjectIndex))
	{
		return;
	}

	if (ObjectIndex >= AlwaysReplicatedObjects.GetNumBits())
	{
		ensureMsgf(false,
			TEXT("UMassCharacterGridFilter::SetAlwaysReplicated. ObjectIndex=%u is greater than numbits available (%u)"),
			ObjectIndex, AlwaysReplicatedObjects.GetNumBits());
		return;
	}

	AlwaysReplicatedObjects.SetBit(ObjectIndex);

	// Apply immediately to every connection that already exists. AddConnection seeds connections that
	// join later directly from AlwaysReplicatedObjects.
	for (FPerConnectionReplicationInfo& ConnectionReplicationInfo : PerConnectionReplicationInfo)
	{
		if (ConnectionReplicationInfo.bIsValid)
		{
			ConnectionReplicationInfo.ReplicatedObjects.SetBit(ObjectIndex);
		}
	}
}

void UMassCharacterGridFilter::OnInit(const FNetObjectFilterInitParams& NetObjectFilterInitParams)
{
	Super::OnInit(NetObjectFilterInitParams);
	
	CurrentMaxInternalIndex = NetObjectFilterInitParams.CurrentMaxInternalIndex;
	PerConnectionReplicationInfo.SetNum(NetObjectFilterInitParams.MaxConnectionCount + 1);
	AlwaysReplicatedObjects.Init(CurrentMaxInternalIndex);

	ReplicationSystem = NetObjectFilterInitParams.ReplicationSystem;
}

void UMassCharacterGridFilter::OnMaxInternalNetRefIndexIncreased(uint32 NewMaxInternalIndex)
{
	Super::OnMaxInternalNetRefIndexIncreased(NewMaxInternalIndex);
	
	CurrentMaxInternalIndex = NewMaxInternalIndex;
	AlwaysReplicatedObjects.SetNumBits(CurrentMaxInternalIndex);
	for (FPerConnectionReplicationInfo& ConnectionReplicationInfo : PerConnectionReplicationInfo)
	{
		if (ConnectionReplicationInfo.bIsValid)
		{
			ConnectionReplicationInfo.ReplicatedObjects.SetNumBits(CurrentMaxInternalIndex);
		}
	}
}

void UMassCharacterGridFilter::AddConnection(uint32 ConnectionId)
{
	Super::AddConnection(ConnectionId);

	checkSlow(static_cast<int32>(ConnectionId) < PerConnectionReplicationInfo.Num());
	FPerConnectionReplicationInfo& ConnInfo = PerConnectionReplicationInfo[ConnectionId];
	ConnInfo.bIsValid = true;
	ConnInfo.ReplicatedObjects.Init(CurrentMaxInternalIndex);

	// Seed with the always-replicated mask so an object marked before this connection joined is not
	// invisible to it. See SetAlwaysReplicated.
	ConnInfo.ReplicatedObjects.Combine(AlwaysReplicatedObjects, UE::Net::FNetBitArray::OrOp);
}

void UMassCharacterGridFilter::RemoveConnection(uint32 ConnectionId)
{
	checkSlow(static_cast<int32>(ConnectionId) < PerConnectionReplicationInfo.Num());
	PerConnectionReplicationInfo[ConnectionId].Reset();
	
	Super::RemoveConnection(ConnectionId);
}

void UMassCharacterGridFilter::RemoveObject(UE::Net::FInternalNetRefIndex ObjectNetIndex, const FNetObjectFilteringInfo& Info)
{
	// Iris recycles the index for an unrelated object, and nothing else clears these bits.
	if (ObjectNetIndex < AlwaysReplicatedObjects.GetNumBits())
	{
		AlwaysReplicatedObjects.ClearBit(ObjectNetIndex);
	}

	for (FPerConnectionReplicationInfo& ConnectionReplicationInfo : PerConnectionReplicationInfo)
	{
		if (ConnectionReplicationInfo.bIsValid && ObjectNetIndex < ConnectionReplicationInfo.ReplicatedObjects.GetNumBits())
		{
			ConnectionReplicationInfo.ReplicatedObjects.ClearBit(ObjectNetIndex);
		}
	}

	Super::RemoveObject(ObjectNetIndex, Info);
}

void UMassCharacterGridFilter::Filter(FNetObjectFilteringParams& NetObjectFilteringParams)
{
	// Everything below mutates shared state unsynchronized, relying on Iris filtering serially on GT.
	checkf(IsInGameThread(), TEXT("UMassCharacterGridFilter::Filter requires the game thread."));

	// Apply base filter
	Super::Filter(NetObjectFilteringParams);

	IRIS_PROFILER_SCOPE(UMassCharacterGridFilter_Filter);

	ApplyPendingReplicationUpdates();

	// Further filter based on replication list
	checkSlow(static_cast<int32>(NetObjectFilteringParams.ConnectionId) < PerConnectionReplicationInfo.Num());
	const FPerConnectionReplicationInfo& ConnectionInfo = PerConnectionReplicationInfo[NetObjectFilteringParams.ConnectionId];
	if (ensureMsgf(ConnectionInfo.ReplicatedObjects.GetNumBits() == GetFilteredObjects().GetNumBits(), TEXT(
		"Mismatching BitArrays. ReplicatedObjects=%u != FilteredObjects=%u"), ConnectionInfo.ReplicatedObjects.GetNumBits(), GetFilteredObjects().GetNumBits()))
	{
		// Apply list of replicated characters
		NetObjectFilteringParams.OutAllowedObjects.Combine(UE::Net::MakeNetBitArrayView(ConnectionInfo.ReplicatedObjects),
			UE::Net::FNetBitArrayView::AndOp);
	}
}

void UMassCharacterGridFilter::ApplyPendingReplicationUpdates()
{
	if (!IsValid(CharacterSubsystem))
	{
		// Every link here is optional: the filter can be initialized before a bridge/net driver/world
		// is available, and the bridge may not be a UEngineReplicationBridge at all.
		UEngineReplicationBridge* ReplicationBridge = IsValid(ReplicationSystem)
			? ReplicationSystem->GetReplicationBridgeAs<UEngineReplicationBridge>()
			: nullptr;
		UNetDriver* NetDriver = ReplicationBridge != nullptr ? ReplicationBridge->GetNetDriver() : nullptr;
		UWorld* World = NetDriver != nullptr ? NetDriver->GetWorld() : nullptr;
		if (World != nullptr)
		{
			CharacterSubsystem = World->GetSubsystem<UMassCharacterSubsystem>();
		}
	}
	if (!IsValid(CharacterSubsystem))
	{
		return;
	}
	
	const TArray<UMassCharacterSubsystem::FPawnReplicationUpdateInfo>& PendingUpdates = CharacterSubsystem->GetPendingPawnReplicationUpdateInfos();
	if (PendingUpdates.Num() > 0)
	{
		for (const UMassCharacterSubsystem::FPawnReplicationUpdateInfo& UpdateInfo : PendingUpdates)
		{
			SetReplicatedToConnection(UpdateInfo.NetRefHandle, UpdateInfo.ConnectionId, UpdateInfo.bShouldReplicate);
		}
		CharacterSubsystem->ClearPendingPawnReplicationUpdateInfos();
	}

	const TArray<UE::Net::FNetRefHandle>& PendingAlwaysReplicated = CharacterSubsystem->GetPendingAlwaysReplicatedRefHandles();
	if (PendingAlwaysReplicated.Num() > 0)
	{
		for (const UE::Net::FNetRefHandle& RefHandle : PendingAlwaysReplicated)
		{
			SetAlwaysReplicated(RefHandle);
		}
		CharacterSubsystem->ClearPendingAlwaysReplicatedRefHandles();
	}
}
