// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tests/ReplicationSystem/ReplicatedTestObject.h"

#include "ReplicatedTestObjectWithCallbackOrder.generated.h"

class UReplicationSystem;

/**
 * Test object that stamps every client receive-path callback it gets with a value from a counter shared by every instance
 * on the same node, so tests can assert the relative order of NetInit, PostNetReceive, RepNotifies, RPCs and
 * PostInitSubObjects across a root object and its subobjects. Works as a root object or as a subobject.
 *
 * Replicates the inherited members only: IntA has no RepNotify, IntDWithOnRep has one.
 */
UCLASS()
class UTestReplicatedObjectWithCallbackOrder : public UTestReplicatedIrisObject
{
	GENERATED_BODY()

public:

	/**
	 * Set on the server instance before its first replication. Travels in the creation header, and makes the client factory
	 * request EReplicationBridgeCreateNetRefHandleResultFlags::AlwaysNetInitSubObjectsBeforeRoot for the client instance.
	 */
	bool bAlwaysNetInitSubObjectsBeforeRoot = false;

	/** Makes this the server side instance, so its RPCs are sent to the remote rather than executed locally. Pass the root object when this is a subobject. */
	void InitAsServerObject(UReplicationSystem* InReplicationSystem, UTestReplicatedObjectWithCallbackOrder* InRootObject = nullptr);

	/** Forget every recorded callback on this instance so a later replication update can be inspected on its own. */
	void ResetRecordedCallbacks();

	virtual int32 GetFunctionCallspace(UFunction* Function, FFrame* Stack) override;
	virtual bool CallRemoteFunction(UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack) override;

	UPROPERTY(Transient)
	TObjectPtr<UReplicationSystem> ReplicationSystem = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTestReplicatedObjectWithCallbackOrder> RootObject = nullptr;

	bool bIsServerObject = false;

	UFUNCTION(Reliable, Client)
	void ClientRPC_Record();

	/** Order stamps from the shared counter. Only comparable within a single replication update. */
	int32 NetInitOrder = INDEX_NONE;
	int32 PostNetReceiveOrder = INDEX_NONE;
	int32 RepNotifyOrder = INDEX_NONE;
	int32 ClientRPCOrder = INDEX_NONE;
	int32 PostInitSubObjectsOrder = INDEX_NONE;

	int32 NetInitCount = 0;
	int32 PostNetReceiveCount = 0;
	int32 RepNotifyCount = 0;
	int32 ClientRPCCount = 0;
	int32 PostInitSubObjectsCount = 0;

	// State of the instance the last time it was net-initialized.
	int32 IntAWhenNetInit = 0;
	int32 IntDWhenNetInit = 0;
	bool bPostNetReceiveCalledWhenNetInit = false;
	bool bRepNotifyCalledWhenNetInit = false;
	bool bClientRPCCalledWhenNetInit = false;

	virtual void PostNetReceive() override;
	virtual void OnNetInit() override;
	virtual void OnPostInitSubObjects() override;

protected:

	virtual void OnRep_IntD() override;

private:

	/** Reads the next stamp off the factory that owns this client instance. Returns INDEX_NONE on the server, which has no owning bridge. */
	int32 TakeNextCallbackOrder();
};
