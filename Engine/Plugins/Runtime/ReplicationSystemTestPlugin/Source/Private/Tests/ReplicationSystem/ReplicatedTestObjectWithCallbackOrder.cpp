// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReplicatedTestObjectWithCallbackOrder.h"
#include "ReplicatedTestObjectFactory.h"

#include "Iris/ReplicationSystem/ReplicationSystem.h"

#include "Net/Core/Misc/NetContext.h"
#include "Net/UnrealNetwork.h"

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

	ServerFrameStampWhenNetInit = INDEX_NONE;
	ServerFrameStampWhenPostNetReceive = INDEX_NONE;
	ServerFrameStampWhenRepNotify = INDEX_NONE;
	ServerFrameStampWhenClientRPC = INDEX_NONE;
	ObjectWhenClientRPC = nullptr;
	ObjectRefRepNotifyCount = 0;
	ObjectRefWhenRepNotify = nullptr;
	ServerFrameStampWhenObjectRefRepNotify = INDEX_NONE;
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

void UTestReplicatedObjectWithCallbackOrder::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = false;
	DOREPLIFETIME_WITH_PARAMS_FAST(ThisClass, ObjectRef, Params);
}

void UTestReplicatedObjectWithCallbackOrder::PostNetReceive()
{
	Super::PostNetReceive();

	PostNetReceiveOrder = TakeNextCallbackOrder();
	++PostNetReceiveCount;
	ServerFrameStampWhenPostNetReceive = UE::Net::FNetContext::GetReceivedServerFrameStamp();
}

void UTestReplicatedObjectWithCallbackOrder::OnRep_IntD()
{
	Super::OnRep_IntD();

	RepNotifyOrder = TakeNextCallbackOrder();
	++RepNotifyCount;
	ServerFrameStampWhenRepNotify = UE::Net::FNetContext::GetReceivedServerFrameStamp();
}

void UTestReplicatedObjectWithCallbackOrder::OnRep_ObjectRef()
{
	++ObjectRefRepNotifyCount;
	ObjectRefWhenRepNotify = ObjectRef;
	ServerFrameStampWhenObjectRefRepNotify = UE::Net::FNetContext::GetReceivedServerFrameStamp();
}

void UTestReplicatedObjectWithCallbackOrder::OnNetInit()
{
	NetInitOrder = TakeNextCallbackOrder();
	++NetInitCount;
	ServerFrameStampWhenNetInit = UE::Net::FNetContext::GetReceivedServerFrameStamp();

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
	ServerFrameStampWhenClientRPC = UE::Net::FNetContext::GetReceivedServerFrameStamp();
}

void UTestReplicatedObjectWithCallbackOrder::ClientRPC_RecordWithObject_Implementation(UObject* Object)
{
	ObjectWhenClientRPC = Object;
	ClientRPC_Record_Implementation();
}
