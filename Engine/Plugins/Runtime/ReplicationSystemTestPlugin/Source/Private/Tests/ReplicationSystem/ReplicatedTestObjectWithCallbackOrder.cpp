// Copyright Epic Games, Inc. All Rights Reserved.

#include "ReplicatedTestObjectWithCallbackOrder.h"
#include "ReplicatedTestObjectFactory.h"

#include "Iris/ReplicationSystem/ReplicationSystem.h"

void UTestReplicatedObjectWithCallbackOrder::InitAsServerObject(UReplicationSystem* InReplicationSystem, UTestReplicatedObjectWithCallbackOrder* InRootObject)
{
	bIsServerObject = true;
	ReplicationSystem = InReplicationSystem;
	RootObject = InRootObject;
}

void UTestReplicatedObjectWithCallbackOrder::ResetRecordedCallbacks()
{
	NetInitOrder = INDEX_NONE;
	PostNetReceiveOrder = INDEX_NONE;
	RepNotifyOrder = INDEX_NONE;
	ClientRPCOrder = INDEX_NONE;
	PostInitSubObjectsOrder = INDEX_NONE;

	NetInitCount = 0;
	PostNetReceiveCount = 0;
	RepNotifyCount = 0;
	ClientRPCCount = 0;
	PostInitSubObjectsCount = 0;

	IntAWhenNetInit = 0;
	IntDWhenNetInit = 0;
	bPostNetReceiveCalledWhenNetInit = false;
	bRepNotifyCalledWhenNetInit = false;
	bClientRPCCalledWhenNetInit = false;
}

int32 UTestReplicatedObjectWithCallbackOrder::GetFunctionCallspace(UFunction* Function, FFrame* Stack)
{
	return bIsServerObject ? FunctionCallspace::Remote : FunctionCallspace::Local;
}

bool UTestReplicatedObjectWithCallbackOrder::CallRemoteFunction(UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack)
{
	return ReplicationSystem->SendRPC(RootObject ? ToRawPtr(RootObject) : this, RootObject ? this : nullptr, Function, Parameters);
}

int32 UTestReplicatedObjectWithCallbackOrder::TakeNextCallbackOrder()
{
	UReplicatedTestObjectBridge* TestBridge = Cast<UReplicatedTestObjectBridge>(ClientOwningBridge);
	if (UReplicatedTestObjectFactory* TestFactory = TestBridge ? TestBridge->GetTestObjectFactory() : nullptr)
	{
		return TestFactory->CallbackOrderCounter++;
	}

	return INDEX_NONE;
}

void UTestReplicatedObjectWithCallbackOrder::PostNetReceive()
{
	Super::PostNetReceive();

	PostNetReceiveOrder = TakeNextCallbackOrder();
	++PostNetReceiveCount;
}

void UTestReplicatedObjectWithCallbackOrder::OnRep_IntD()
{
	Super::OnRep_IntD();

	RepNotifyOrder = TakeNextCallbackOrder();
	++RepNotifyCount;
}

void UTestReplicatedObjectWithCallbackOrder::OnNetInit()
{
	NetInitOrder = TakeNextCallbackOrder();
	++NetInitCount;

	IntAWhenNetInit = IntA;
	IntDWhenNetInit = IntDWithOnRep;
	bPostNetReceiveCalledWhenNetInit = PostNetReceiveCount > 0;
	bRepNotifyCalledWhenNetInit = RepNotifyCount > 0;
	bClientRPCCalledWhenNetInit = ClientRPCCount > 0;
}

void UTestReplicatedObjectWithCallbackOrder::OnPostInitSubObjects()
{
	PostInitSubObjectsOrder = TakeNextCallbackOrder();
	++PostInitSubObjectsCount;
}

void UTestReplicatedObjectWithCallbackOrder::ClientRPC_Record_Implementation()
{
	ClientRPCOrder = TakeNextCallbackOrder();
	++ClientRPCCount;
}
