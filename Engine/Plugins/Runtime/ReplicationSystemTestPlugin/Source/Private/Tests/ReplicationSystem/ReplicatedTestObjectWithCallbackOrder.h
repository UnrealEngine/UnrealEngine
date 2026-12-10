// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tests/ReplicationSystem/ReplicatedTestObject.h"

#include "ReplicatedTestObjectWithCallbackOrder.generated.h"

class UReplicationSystem;

/**
 * Test object that stamps every client receive-path callback it gets with a value from a counter shared by every instance
 * on the same node, so tests can assert the relative order of NetInit, PostNetReceive, RepNotifies, RPCs and
 * PostInitSubObjects across a root object and its subobjects. Works as a root object or as a subobject.
 *
 * Replicates the inherited members, IntA without RepNotify and IntDWithOnRep with one, plus ObjectRef with a RepNotify.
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

	/** Records like ClientRPC_Record. The reference lets a test hold the RPC back until Object resolves. */
	UFUNCTION(Reliable, Client)
	void ClientRPC_RecordWithObject(UObject* Object);

	UPROPERTY(Transient)
	TObjectPtr<UObject> ObjectWhenClientRPC = nullptr;

	UPROPERTY(Transient, ReplicatedUsing=OnRep_ObjectRef)
	TObjectPtr<UObject> ObjectRef = nullptr;

	/** State of the last OnRep_ObjectRef call */
	int32 ObjectRefRepNotifyCount = 0;
	UPROPERTY(Transient)
	TObjectPtr<UObject> ObjectRefWhenRepNotify = nullptr;
	int32 ServerFrameStampWhenObjectRefRepNotify = INDEX_NONE;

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

	/** UE::Net::FNetContext::GetReceivedServerFrameStamp() seen by the last call of each callback. */
	int32 ServerFrameStampWhenNetInit = INDEX_NONE;
	int32 ServerFrameStampWhenPostNetReceive = INDEX_NONE;
	int32 ServerFrameStampWhenRepNotify = INDEX_NONE;
	int32 ServerFrameStampWhenClientRPC = INDEX_NONE;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void PostNetReceive() override;
	virtual void OnNetInit() override;
	virtual void OnPostInitSubObjects() override;

protected:

	virtual void OnRep_IntD() override;

	UFUNCTION()
	void OnRep_ObjectRef();

private:

	/** Reads the next stamp off the factory that owns this client instance. Returns INDEX_NONE on the server, which has no owning bridge. */
	int32 TakeNextCallbackOrder();
};
