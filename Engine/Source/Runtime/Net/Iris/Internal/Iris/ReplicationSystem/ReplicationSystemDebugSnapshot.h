// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Math/Vector.h"
#include "UObject/WeakObjectPtr.h"

class UObject;
class UReplicationSystem;

// Debug snapshots of replication system state, built on demand on the game thread.
namespace UE::Net
{

enum class EReplicatedObjectFilterInfo : uint8
{
	Exclude,
	Include,
};

/** A replicated object as seen by a replication system. */
struct FReplicatedObjectDebugInfo
{
	FNetRefHandle NetRefHandle;

	/** Null when the instance is gone. */
	TWeakObjectPtr<UObject> Instance;

	/** Name of the replication protocol, normally that of the class. */
	FString ProtocolName;

	/** Root object owning this object, invalid for a root object. */
	FNetRefHandle RootObject;

	/** All subobjects of a root object, direct children of a subobject. */
	int32 NumSubObjects = 0;

	/** Filter status for the connection the snapshot was taken for, same text as Net.Iris.PrintRelevantObjectsToConnection WithFilter. Empty unless requested. */
	FString FilterInfo;
};

/** State of a replicated object for one connection. */
struct FReplicatedObjectConnectionDebugInfo
{
	uint32 ConnectionId = 0U;

	/** Whether the object is in scope for the connection after filtering. */
	bool bIsRelevant = false;

	/** Same value as the Priority of the Prioritizer line of Net.Iris.PrintNetInfoOfObject. For a subobject it's the priority of its root object. */
	float Priority = 0.0f;

	/** Same text as the ReplicationWriter line of Net.Iris.PrintNetInfoOfObject. */
	FString ReplicationWriterInfo;

	/** Same text as the FilterInfo line of Net.Iris.PrintNetInfoOfObject. For a subobject it's the filter status of its root object. */
	FString FilterInfo;
};

/** State of one replicated object, with its state for every valid connection on a server. */
struct FReplicatedObjectNetDebugInfo
{
	FReplicatedObjectDebugInfo Object;

	bool bHasWorldLocation = false;
	FVector WorldLocation = FVector::ZeroVector;
	float CullDistance = 0.0f;

	/** Empty on a client. */
	TArray<FReplicatedObjectConnectionDebugInfo> Connections;
};

/** Gets every root object registered for replication, regardless of filtering. Returns false and sets OutError on failure. */
IRISCORE_API bool GetReplicatedRootObjects(const UReplicationSystem* ReplicationSystem, TArray<FReplicatedObjectDebugInfo>& OutObjects, FString& OutError);

/** Gets the root objects relevant to a connection. Server only. Returns false and sets OutError on failure. */
IRISCORE_API bool GetRelevantRootObjects(
	const UReplicationSystem* ReplicationSystem,
	uint32 ConnectionId,
	EReplicatedObjectFilterInfo FilterInfo,
	TArray<FReplicatedObjectDebugInfo>& OutObjects,
	FString& OutError);

/** Gets the state of a replicated root object or subobject. Returns false and sets OutError on failure, including when Object isn't replicated by ReplicationSystem. */
IRISCORE_API bool GetReplicatedObjectNetInfo(
	const UReplicationSystem* ReplicationSystem,
	const UObject* Object,
	FReplicatedObjectNetDebugInfo& OutInfo,
	FString& OutError);

} // end namespace UE::Net
