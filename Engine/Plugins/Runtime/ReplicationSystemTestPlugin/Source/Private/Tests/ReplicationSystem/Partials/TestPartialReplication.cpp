// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/Partials/PartialReplicationTestTypes.h"
#include "Tests/ReplicationSystem/Partials/PartialReplicationTestPartials.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Tests/ReplicationSystem/RPC/RPCTestFixture.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"

namespace UE::Net::Private
{

#if WITH_PUSH_MODEL

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialPushBasedPropertyReplicatesWhenMarkedDirty)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->GetPartial<FTestPartialReplicatedState>().SetPushInt(3);
	ServerObject->SetOwnerInt(4);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().PushInt, 3);
	UE_NET_ASSERT_EQ(ClientObject->OwnerInt, 4);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialPolledPropertyReplicates)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->GetPartial<FTestPartialReplicatedState>().PolledInt = 7;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().PolledInt, 7);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialCompareAssignMarksOwnerDirty)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	FTestPartialReplicatedState& ServerState = ServerObject->GetPartial<FTestPartialReplicatedState>();
	ServerState.CompareAssignPushInt(4);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ServerState.PushInt, 4);
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().PushInt, 4);

	ServerState.CompareAssignPushInt(8);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().PushInt, 8);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialOwnerOnlyPropertyReplicatesOnlyToOwner)
{
	FReplicationSystemTestClient* NonOwnerClient = GetClient();
	FReplicationSystemTestClient* OwnerClient = AddClient();

	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	GetServer()->ReplicationSystem->SetOwningNetConnection(GetHandle(ServerObject), OwnerClient->ConnectionIdOnServer);
	UpdateAndSend();

	UTestPartialReplicationObject* OwnerObject = GetClientObject<UTestPartialReplicationObject>(ServerObject, OwnerClient);
	UTestPartialReplicationObject* NonOwnerObject = GetClientObject<UTestPartialReplicationObject>(ServerObject, NonOwnerClient);
	UE_NET_ASSERT_NE(OwnerObject, nullptr);
	UE_NET_ASSERT_NE(NonOwnerObject, nullptr);

	ServerObject->GetPartial<FTestPartialReplicatedState>().SetOwnerOnlyInt(1);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(OwnerObject->GetPartial<FTestPartialReplicatedState>().OwnerOnlyInt, 1);
	UE_NET_ASSERT_EQ(NonOwnerObject->GetPartial<FTestPartialReplicatedState>().OwnerOnlyInt, 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialCustomConditionReEnableReplicatesCurrentValue)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	FTestPartialReplicatedState& ServerState = ServerObject->GetPartial<FTestPartialReplicatedState>();
	ServerState.SetCustomIntConditionActive(false);
	ServerState.SetCustomInt(5);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().CustomInt, 0);

	ServerState.SetCustomIntConditionActive(true);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().CustomInt, 5);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialDynamicConditionControlsReplication)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	// The default dynamic condition replicates
	FTestPartialReplicatedState& ServerState = ServerObject->GetPartial<FTestPartialReplicatedState>();
	ServerState.DynamicInt = 3;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().DynamicInt, 3);

	ServerState.SetDynamicIntCondition(COND_Never);
	ServerState.DynamicInt = 4;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().DynamicInt, 3);

	ServerState.SetDynamicIntCondition(COND_None);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().DynamicInt, 4);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialPropertyDisabledByOwnerDoesNotReplicate)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	FTestPartialReplicatedState& ServerState = ServerObject->GetPartial<FTestPartialReplicatedState>();
	ServerState.DisabledInt = 5;
	ServerState.PolledInt = 6;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().DisabledInt, 0);
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialReplicatedState>().PolledInt, 6);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialStaticArrayElementReplicates)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->GetPartial<FTestPartialReplicatedState>().SetStaticArrayElement(1, 9);
	UpdateAndSend();
	const FTestPartialReplicatedState& ClientState = ClientObject->GetPartial<FTestPartialReplicatedState>();
	UE_NET_ASSERT_EQ(ClientState.PartialStaticArray[0], 0);
	UE_NET_ASSERT_EQ(ClientState.PartialStaticArray[1], 9);
	UE_NET_ASSERT_EQ(ClientState.PartialStaticArray[2], 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialRepNotifyReceivesOldValue)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	FTestPartialReplicatedState& ServerState = ServerObject->GetPartial<FTestPartialReplicatedState>();
	const FTestPartialReplicatedState& ClientState = ClientObject->GetPartial<FTestPartialReplicatedState>();

	ServerState.SetNotifiedInt(5);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientState.NotifiedInt, 5);
	UE_NET_ASSERT_EQ(ClientState.NotifiedIntRepCount, 1);
	UE_NET_ASSERT_EQ(ClientState.NotifiedIntOldValue, 0);

	ServerState.SetNotifiedInt(7);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientState.NotifiedInt, 7);
	UE_NET_ASSERT_EQ(ClientState.NotifiedIntRepCount, 2);
	UE_NET_ASSERT_EQ(ClientState.NotifiedIntOldValue, 5);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialSharedRepNotifyIsCalledForEachProperty)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	const FTestPartialReplicatedState& ClientState = ClientObject->GetPartial<FTestPartialReplicatedState>();

	ServerObject->GetPartial<FTestPartialReplicatedState>().SetSharedNotifyInts(1, 2);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientState.SharedNotifyIntA, 1);
	UE_NET_ASSERT_EQ(ClientState.SharedNotifyIntB, 2);
	UE_NET_ASSERT_EQ(ClientState.SharedRepCount, 2);

	ServerObject->GetPartial<FTestPartialReplicatedState>().SetSharedNotifyInts(1, 3);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientState.SharedNotifyIntB, 3);
	UE_NET_ASSERT_EQ(ClientState.SharedRepCount, 3);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialFastArrayReplicates)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	FTestFastArrayReplicationState_FastArrayItem Item;
	Item.bRepBool = true;
	Item.NotRepInt32 = 0;
	Item.RepInt32 = 3;
	ServerObject->GetPartial<FTestPartialReplicatedReferences>().FastArray.Edit().Add(Item);
	UpdateAndSend();

	const FTestPartialReplicatedReferences& ClientReferences = ClientObject->GetPartial<FTestPartialReplicatedReferences>();
	UE_NET_ASSERT_EQ(ClientReferences.FastArray.GetItemArray().Num(), 1);
	UE_NET_ASSERT_EQ(ClientReferences.FastArray.GetItemArray()[0].RepInt32, 3);
	UE_NET_ASSERT_TRUE(ClientReferences.FastArray.GetItemArray()[0].bRepBool);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialScriptInterfaceReferenceReplicates)
{
	UTestScriptInterfaceReplicatedObject* ServerReferencedObject = GetServer()->CreateObject<UTestScriptInterfaceReplicatedObject>();
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	ServerObject->GetPartial<FTestPartialReplicatedReferences>().InterfaceObject = TScriptInterface<IIrisTestInterface>(ServerReferencedObject);
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UTestScriptInterfaceReplicatedObject* ClientReferencedObject = GetClientObject<UTestScriptInterfaceReplicatedObject>(ServerReferencedObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientReferencedObject, nullptr);

	const TScriptInterface<IIrisTestInterface>& ClientInterface = ClientObject->GetPartial<FTestPartialReplicatedReferences>().InterfaceObject;
	UE_NET_ASSERT_EQ(ClientInterface.GetObject(), static_cast<UObject*>(ClientReferencedObject));
	UE_NET_ASSERT_NE(ClientInterface.GetInterface(), nullptr);
	UE_NET_ASSERT_TRUE(ClientInterface->IsInterfaceFunctionOverridden());
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialOfDerivedClassReplicatesAndDisablesBasePartialProperty)
{
	UTestPartialReplicationDerivedObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationDerivedObject>();
	UpdateAndSend();

	UTestPartialReplicationDerivedObject* ClientObject = GetClientObject<UTestPartialReplicationDerivedObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	FTestPartialReplicatedState& ServerState = ServerObject->GetPartial<FTestPartialReplicatedState>();
	ServerState.SetPushInt(1);
	ServerState.PolledInt = 2;
	ServerObject->GetPartial<FTestPartialDerivedReplicatedState>().SetDerivedPartialInt(3);
	ServerObject->DerivedInt = 4;
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationDerivedObject, DerivedInt, ServerObject);
	UpdateAndSend();

	const FTestPartialReplicatedState& ClientState = ClientObject->GetPartial<FTestPartialReplicatedState>();
	UE_NET_ASSERT_EQ(ClientState.PushInt, 1);
	UE_NET_ASSERT_EQ(ClientState.PolledInt, 0);
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialDerivedReplicatedState>().DerivedPartialInt, 3);
	UE_NET_ASSERT_EQ(ClientObject->DerivedInt, 4);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialVirtualRepNotifyCallsBaseImplementation)
{
	UTestPartialReplicationObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationObject>();
	UpdateAndSend();

	UTestPartialReplicationObject* ClientObject = GetClientObject<UTestPartialReplicationObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->GetPartial<FTestPartialVirtualRep>().SetVirtualInt(5);
	UpdateAndSend();

	const FTestPartialVirtualRep& ClientRep = ClientObject->GetPartial<FTestPartialVirtualRep>();
	UE_NET_ASSERT_EQ(ClientRep.VirtualInt, 5);
	UE_NET_ASSERT_EQ(ClientRep.VirtualIntRepCount, 1);
	UE_NET_ASSERT_EQ(ClientRep.LastRepKind, 1);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PartialVirtualRepNotifyCallsOverridingPartial)
{
	UTestPartialReplicationDerivedObject* ServerObject = GetServer()->CreateObject<UTestPartialReplicationDerivedObject>();
	UpdateAndSend();

	UTestPartialReplicationDerivedObject* ClientObject = GetClientObject<UTestPartialReplicationDerivedObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->GetPartial<FTestPartialVirtualRep>().SetVirtualInt(6);
	UpdateAndSend();

	const FTestPartialVirtualRep& ClientRep = ClientObject->GetPartial<FTestPartialVirtualRep>();
	UE_NET_ASSERT_EQ(ClientRep.VirtualInt, 6);
	UE_NET_ASSERT_EQ(ClientRep.VirtualIntRepCount, 1);
	UE_NET_ASSERT_EQ(ClientRep.LastRepKind, 2);
}

#endif // WITH_PUSH_MODEL

/** Spawns a UTestPartialReplicationObject owned by the client and delivers packets in either direction. */
class FTestPartialRPCFixture : public FRPCTestFixture
{
protected:
	void SpawnObjects()
	{
		Client = CreateClient();

		ServerObject = Server->CreateObject<UTestPartialReplicationObject>();
		ServerObject->bIsServerObject = true;
		ServerObject->ReplicationSystem = Server->GetReplicationSystem();
		Server->ReplicationSystem->SetOwningNetConnection(ServerObject->NetRefHandle, Client->ConnectionIdOnServer);

		DeliverToClient();

		ClientObject = Cast<UTestPartialReplicationObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
		if (ClientObject)
		{
			ClientObject->ReplicationSystem = Client->GetReplicationSystem();
		}
	}

	void DeliverToClient()
	{
		Server->NetUpdate();
		Server->SendAndDeliverTo(Client, true);
		Server->PostSendUpdate();
	}

	void DeliverToServer()
	{
		Client->UpdateAndSend(Server);
	}

	FReplicationSystemTestClient* Client = nullptr;
	UTestPartialReplicationObject* ServerObject = nullptr;
	UTestPartialReplicationObject* ClientObject = nullptr;
};

UE_NET_TEST_FIXTURE(FTestPartialRPCFixture, PartialClientRPCWithParam)
{
	SpawnObjects();
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->GetPartial<FTestPartialRPCs>().ClientRPCWithParam(0xBABA);
	UE_NET_ASSERT_EQ(ServerObject->GetPartial<FTestPartialRPCs>().ClientRPCWithParamValue, 0);

	DeliverToClient();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialRPCs>().ClientRPCWithParamValue, 0xBABA);
}

UE_NET_TEST_FIXTURE(FTestPartialRPCFixture, PartialServerRPCWithValidation)
{
	SpawnObjects();
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ClientObject->GetPartial<FTestPartialRPCs>().ServerRPCWithValidation(5);
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialRPCs>().ServerRPCWithValidationCallCount, 0);

	DeliverToServer();
	const FTestPartialRPCs& ServerRPCs = ServerObject->GetPartial<FTestPartialRPCs>();
	UE_NET_ASSERT_EQ(ServerRPCs.ServerRPCWithValidationCallCount, 1);
	UE_NET_ASSERT_EQ(ServerRPCs.ServerRPCWithValidationValue, 5);
}

UE_NET_TEST_FIXTURE(FTestPartialRPCFixture, PartialMulticastUnreliableRPCExecutesOnServerAndClient)
{
	SpawnObjects();
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->GetPartial<FTestPartialRPCs>().MulticastUnreliableRPC(11);
	UE_NET_ASSERT_EQ(ServerObject->GetPartial<FTestPartialRPCs>().MulticastUnreliableRPCCallCount, 1);

	DeliverToClient();
	const FTestPartialRPCs& ClientRPCs = ClientObject->GetPartial<FTestPartialRPCs>();
	UE_NET_ASSERT_EQ(ClientRPCs.MulticastUnreliableRPCCallCount, 1);
	UE_NET_ASSERT_EQ(ClientRPCs.MulticastUnreliableRPCValue, 11);
}

UE_NET_TEST_FIXTURE(FTestPartialRPCFixture, PartialConstClientRPC)
{
	SpawnObjects();
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	const UTestPartialReplicationObject* ConstServerObject = ServerObject;
	ConstServerObject->GetPartial<FTestPartialRPCs>().ClientConstRPC(13);

	DeliverToClient();
	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialRPCs>().ClientConstRPCValue, 13);
}

UE_NET_TEST_FIXTURE(FTestPartialRPCFixture, PartialServerRPCWithNetSerializeParam)
{
	SpawnObjects();
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ClientObject->GetPartial<FTestPartialRPCs>().ServerRPCWithNetSerializeParam(FVector_NetQuantize(1.0, 2.0, 3.0));

	DeliverToServer();
	UE_NET_ASSERT_TRUE(ServerObject->GetPartial<FTestPartialRPCs>().ServerRPCWithNetSerializeParamValue.Equals(FVector(1.0, 2.0, 3.0)));
}

}
