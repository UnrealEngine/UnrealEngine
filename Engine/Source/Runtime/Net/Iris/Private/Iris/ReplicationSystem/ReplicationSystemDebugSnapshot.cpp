// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/ReplicationSystem/ReplicationSystemDebugSnapshot.h"

#include "CoreGlobals.h"
#include "Iris/ReplicationSystem/Filtering/ReplicationFiltering.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/Prioritization/ReplicationPrioritization.h"
#include "Iris/ReplicationSystem/ReplicationConnections.h"
#include "Iris/ReplicationSystem/ReplicationProtocol.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/ReplicationWriter.h"
#include "Iris/ReplicationSystem/WorldLocations.h"
#include "Misc/Optional.h"
#include "Net/Core/NetBitArray.h"
#include "Net/Core/Trace/NetDebugName.h"
#include "UObject/Object.h"

namespace UE::Net::Private::DebugSnapshot
{

static const FReplicationSystemInternal* GetReadableInternal(const UReplicationSystem* ReplicationSystem, FString& OutError)
{
	if (!IsInGameThread())
	{
		OutError = TEXT("Replication system snapshots can only be taken on the game thread.");
		return nullptr;
	}

	if (ReplicationSystem == nullptr)
	{
		OutError = TEXT("There's no replication system.");
		return nullptr;
	}

	const FReplicationSystemInternal* Internal = ReplicationSystem->GetReplicationSystemInternal();
	if (Internal->AreFilterChangesBlocked() || Internal->IsInParallelPhase())
	{
		OutError = TEXT("The replication system is running its send update, its state can't be read until that has finished.");
		return nullptr;
	}

	return Internal;
}

static FReplicatedObjectDebugInfo MakeObjectInfo(const FNetRefHandleManager& NetRefHandleManager, FInternalNetRefIndex ObjectIndex)
{
	const FNetRefHandleManager::FReplicatedObjectData& ObjectData = NetRefHandleManager.GetReplicatedObjectDataNoCheck(ObjectIndex);

	FReplicatedObjectDebugInfo Info;
	Info.NetRefHandle = ObjectData.RefHandle;
	Info.Instance = NetRefHandleManager.GetReplicatedObjectInstance(ObjectIndex);
	if (ObjectData.Protocol && ObjectData.Protocol->DebugName)
	{
		Info.ProtocolName = ObjectData.Protocol->DebugName->Name;
	}
	if (ObjectData.IsSubObject())
	{
		Info.RootObject = NetRefHandleManager.GetNetRefHandleFromInternalIndex(ObjectData.SubObjectRootIndex);
	}
	Info.NumSubObjects = ObjectData.IsSubObject() ? NetRefHandleManager.GetChildSubObjects(ObjectIndex).Num() : NetRefHandleManager.GetSubObjects(ObjectIndex).Num();
	return Info;
}

// A connection's filtering lists aren't sized until its first filtering update.
static bool HasFilteredConnection(const FReplicationFiltering& Filtering, const FNetRefHandleManager& NetRefHandleManager, uint32 ConnectionId)
{
	return Filtering.GetRelevantObjectsInScope(ConnectionId).GetNumBits() == NetRefHandleManager.GetCurrentMaxInternalNetRefIndex();
}

} // end namespace UE::Net::Private::DebugSnapshot

namespace UE::Net
{

bool GetReplicatedRootObjects(const UReplicationSystem* ReplicationSystem, TArray<FReplicatedObjectDebugInfo>& OutObjects, FString& OutError)
{
	using namespace UE::Net::Private;

	const FReplicationSystemInternal* Internal = DebugSnapshot::GetReadableInternal(ReplicationSystem, OutError);
	if (Internal == nullptr)
	{
		return false;
	}

	const FNetRefHandleManager& NetRefHandleManager = Internal->GetNetRefHandleManager();

	FNetBitArray RootObjects;
	RootObjects.Init(NetRefHandleManager.GetCurrentMaxInternalNetRefIndex());
	MakeNetBitArrayView(RootObjects).Set(NetRefHandleManager.GetGlobalScopableInternalIndices(), FNetBitArrayView::AndNotOp, NetRefHandleManager.GetSubObjectInternalIndicesView());

	OutObjects.Reset(static_cast<int32>(RootObjects.CountSetBits()));
	RootObjects.ForAllSetBits([&OutObjects, &NetRefHandleManager](uint32 ObjectIndex)
	{
		OutObjects.Add(DebugSnapshot::MakeObjectInfo(NetRefHandleManager, ObjectIndex));
	});

	return true;
}

bool GetRelevantRootObjects(
	const UReplicationSystem* ReplicationSystem,
	uint32 ConnectionId,
	EReplicatedObjectFilterInfo FilterInfo,
	TArray<FReplicatedObjectDebugInfo>& OutObjects,
	FString& OutError)
{
	using namespace UE::Net::Private;

	const FReplicationSystemInternal* Internal = DebugSnapshot::GetReadableInternal(ReplicationSystem, OutError);
	if (Internal == nullptr)
	{
		return false;
	}

	if (!ReplicationSystem->IsServer())
	{
		OutError = TEXT("Only a server replication system has per connection relevancy.");
		return false;
	}

	if (!Internal->GetConnections().IsValidConnection(ConnectionId))
	{
		OutError = FString::Printf(TEXT("The replication system has no connection with id %u."), ConnectionId);
		return false;
	}

	const FNetRefHandleManager& NetRefHandleManager = Internal->GetNetRefHandleManager();
	const FReplicationFiltering& Filtering = Internal->GetFiltering();

	if (!DebugSnapshot::HasFilteredConnection(Filtering, NetRefHandleManager, ConnectionId))
	{
		OutError = FString::Printf(TEXT("Connection %u hasn't been through a filtering update yet."), ConnectionId);
		return false;
	}

	FNetBitArray RootObjects;
	RootObjects.Init(NetRefHandleManager.GetCurrentMaxInternalNetRefIndex());
	MakeNetBitArrayView(RootObjects).Set(Filtering.GetRelevantObjectsInScope(ConnectionId), FNetBitArrayView::AndNotOp, NetRefHandleManager.GetSubObjectInternalIndicesView());
	// An object removed from scope stays in the connection's list until the next filtering update.
	MakeNetBitArrayView(RootObjects).Combine(NetRefHandleManager.GetGlobalScopableInternalIndices(), FNetBitArrayView::AndOp);

	OutObjects.Reset(static_cast<int32>(RootObjects.CountSetBits()));
	RootObjects.ForAllSetBits([&OutObjects, &NetRefHandleManager, &Filtering, ConnectionId, FilterInfo](uint32 ObjectIndex)
	{
		FReplicatedObjectDebugInfo& Info = OutObjects.Add_GetRef(DebugSnapshot::MakeObjectInfo(NetRefHandleManager, ObjectIndex));
		if (FilterInfo == EReplicatedObjectFilterInfo::Include)
		{
			Info.FilterInfo = Filtering.PrintFilterObjectInfo(ObjectIndex, ConnectionId);
		}
	});

	return true;
}

bool GetReplicatedObjectNetInfo(
	const UReplicationSystem* ReplicationSystem,
	const UObject* Object,
	FReplicatedObjectNetDebugInfo& OutInfo,
	FString& OutError)
{
	using namespace UE::Net::Private;

	const FReplicationSystemInternal* Internal = DebugSnapshot::GetReadableInternal(ReplicationSystem, OutError);
	if (Internal == nullptr)
	{
		return false;
	}

	const FNetRefHandleManager& NetRefHandleManager = Internal->GetNetRefHandleManager();

	const UObjectReplicationBridge* Bridge = ReplicationSystem->GetReplicationBridge();
	const FNetRefHandle NetRefHandle = (Bridge && Object) ? Bridge->GetReplicatedRefHandle(Object) : FNetRefHandle();
	const FInternalNetRefIndex ObjectIndex = NetRefHandleManager.GetInternalIndex(NetRefHandle);
	if (ObjectIndex == InvalidInternalNetRefIndex)
	{
		OutError = FString::Printf(TEXT("%s is not replicated by this replication system."), *GetPathNameSafe(Object));
		return false;
	}

	OutInfo = FReplicatedObjectNetDebugInfo();
	OutInfo.Object = DebugSnapshot::MakeObjectInfo(NetRefHandleManager, ObjectIndex);

	if (const TOptional<FWorldLocations::FWorldInfo> WorldInfo = Internal->GetWorldLocations().GetWorldInfo(ObjectIndex))
	{
		OutInfo.bHasWorldLocation = true;
		OutInfo.WorldLocation = WorldInfo->WorldLocation;
		OutInfo.CullDistance = WorldInfo->CullDistance;
	}

	if (ReplicationSystem->IsServer())
	{
		const FReplicationConnections& Connections = Internal->GetConnections();
		const FReplicationFiltering& Filtering = Internal->GetFiltering();
		const FReplicationPrioritization& Prioritization = Internal->GetPrioritization();

		// Filters and priorities are set on root objects, subobjects are filtered and scheduled with their root.
		const FInternalNetRefIndex RootObjectIndex = NetRefHandleManager.GetRootObjectInternalIndexOfAnyObject(ObjectIndex);

		// A replication writer with an object limit only has state for the objects below it.
		const uint32 MaxWriterObjectCount = Internal->GetInitParams().MaxReplicationWriterObjectCount;
		const bool bHasWriterInfo = MaxWriterObjectCount == 0U || ObjectIndex < MaxWriterObjectCount;

		Connections.GetValidConnections().ForAllSetBits([&OutInfo, &Connections, &Filtering, &Prioritization, &NetRefHandleManager, ObjectIndex, RootObjectIndex, bHasWriterInfo](uint32 ConnectionId)
		{
			FReplicatedObjectConnectionDebugInfo& ConnectionInfo = OutInfo.Connections.AddDefaulted_GetRef();
			ConnectionInfo.ConnectionId = ConnectionId;
			ConnectionInfo.Priority = Prioritization.GetObjectPriorityForConnection(ConnectionId, RootObjectIndex);
			if (DebugSnapshot::HasFilteredConnection(Filtering, NetRefHandleManager, ConnectionId))
			{
				// An object removed from scope stays in the connection's list until the next filtering update.
				ConnectionInfo.bIsRelevant = NetRefHandleManager.IsScopableIndex(ObjectIndex) && Filtering.GetRelevantObjectsInScope(ConnectionId).IsBitSet(ObjectIndex);
				ConnectionInfo.FilterInfo = Filtering.PrintFilterObjectInfo(RootObjectIndex, ConnectionId);
			}
			else
			{
				ConnectionInfo.FilterInfo = TEXT("The connection hasn't been through a filtering update yet.");
			}

			const FReplicationConnection* Connection = Connections.GetConnection(ConnectionId);
			if (bHasWriterInfo && Connection && Connection->ReplicationWriter)
			{
				ConnectionInfo.ReplicationWriterInfo = Connection->ReplicationWriter->PrintObjectInfo(ObjectIndex);
			}
		});
	}

	return true;
}

} // end namespace UE::Net
