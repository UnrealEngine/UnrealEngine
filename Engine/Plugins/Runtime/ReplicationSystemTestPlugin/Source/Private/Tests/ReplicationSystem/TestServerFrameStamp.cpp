// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "ReplicatedTestObjectWithCallbackOrder.h"
#include "Tests/ReplicationSystem/RPC/RPCTestFixture.h"

#include "Iris/Core/IrisLog.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ReplicationConnections.h"
#include "Iris/ReplicationSystem/ReplicationReader.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"

#include "HAL/IConsoleManager.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/ScopeExit.h"
#include "Net/Core/Misc/NetContext.h"

namespace UE::Net::Private
{

class FServerFrameStampTestFixture : public FRPCTestFixture
{
	typedef FRPCTestFixture Super;

protected:

	static constexpr int32 RootIntDValue = 0x0D00;
	static constexpr int32 SubObjectIntDValue = 0x0F00;

	/** Creates a root object owned by Client, so it can receive client RPCs. */
	UTestReplicatedObjectWithCallbackOrder* CreateServerRootObject(FReplicationSystemTestClient* Client, bool bReplicateServerFrameStamp)
	{
		UObjectReplicationBridge::FRootObjectReplicationParams Params;
		Params.bReplicateServerFrameStamp = bReplicateServerFrameStamp;

		UTestReplicatedObjectWithCallbackOrder* ServerRoot = Server->CreateObjectWithParams<UTestReplicatedObjectWithCallbackOrder>(Params);
		ServerRoot->IntDWithOnRep = RootIntDValue;
		ServerRoot->InitAsServerObject(Server->GetReplicationSystem());
		Server->ReplicationSystem->SetOwningNetConnection(ServerRoot->NetRefHandle, Client->ConnectionIdOnServer);

		return ServerRoot;
	}

	UTestReplicatedObjectWithCallbackOrder* CreateServerSubObject(UTestReplicatedObjectWithCallbackOrder* ServerRoot)
	{
		UTestReplicatedObjectWithCallbackOrder* ServerSubObject = Server->CreateSubObject<UTestReplicatedObjectWithCallbackOrder>(ServerRoot->NetRefHandle);
		ServerSubObject->IntDWithOnRep = SubObjectIntDValue;
		ServerSubObject->InitAsServerObject(Server->GetReplicationSystem(), ServerRoot);

		return ServerSubObject;
	}

	UTestReplicatedObjectWithCallbackOrder* GetClientObject(FReplicationSystemTestClient* Client, UTestReplicatedObjectWithCallbackOrder* ServerObject)
	{
		return Cast<UTestReplicatedObjectWithCallbackOrder>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	}

	/** Reads the flag as it was cached on the client's FReplicatedObjectData, which is what the receive path branches on. */
	bool ClientObjectDataHasServerFrameStamp(FReplicationSystemTestClient* Client, FNetRefHandle Handle)
	{
		const FNetRefHandleManager& NetRefHandleManager = Client->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager();
		const FInternalNetRefIndex InternalIndex = NetRefHandleManager.GetInternalIndex(Handle);

		return InternalIndex != InvalidInternalNetRefIndex && NetRefHandleManager.GetReplicatedObjectDataNoCheck(InternalIndex).bHasServerFrameStamp != 0U;
	}

	int32 GetClientPendingBatchCount(FReplicationSystemTestClient* Client)
	{
		const FReplicationSystemInternal* Internal = Client->GetReplicationSystem()->GetReplicationSystemInternal();
		const FReplicationConnection* Connection = Internal->GetConnections().GetConnection(Client->LocalConnectionId);
		return Connection && Connection->ReplicationReader ? Connection->ReplicationReader->GetPendingBatchCount() : -1;
	}
};

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_NotReplicatedByDefault)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, false);
	ServerRoot->ClientRPC_Record();

	UE_NET_ASSERT_EQ(Server->ReplicationSystem->GetServerFrameStamp(ServerRoot->NetRefHandle), INDEX_NONE);

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_FALSE(ClientObjectDataHasServerFrameStamp(Client, ServerRoot->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientRoot->NetInitCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->PostNetReceiveCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ClientRPCCount, 1);

	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenNetInit, INDEX_NONE);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenPostNetReceive, INDEX_NONE);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, INDEX_NONE);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenClientRPC, INDEX_NONE);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_ReceivedByEveryCallbackOfInitialState)
{
	constexpr int32 ServerFrame = 42;

	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, ServerFrame);
	ServerRoot->ClientRPC_Record();

	UE_NET_ASSERT_EQ(Server->ReplicationSystem->GetServerFrameStamp(ServerRoot->NetRefHandle), ServerFrame);

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_TRUE(ClientObjectDataHasServerFrameStamp(Client, ServerRoot->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientRoot->NetInitCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->PostNetReceiveCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ClientRPCCount, 1);

	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenNetInit, ServerFrame);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenPostNetReceive, ServerFrame);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, ServerFrame);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenClientRPC, ServerFrame);

	UE_NET_ASSERT_EQ(FNetContext::GetReceivedServerFrameStamp(), INDEX_NONE);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_IndexNoneWhenNeverSet)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);

	UE_NET_ASSERT_TRUE(Server->ReplicationSystem->IsReplicatingServerFrameStamp(ServerRoot->NetRefHandle));
	UE_NET_ASSERT_EQ(Server->ReplicationSystem->GetServerFrameStamp(ServerRoot->NetRefHandle), INDEX_NONE);

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenNetInit, INDEX_NONE);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, INDEX_NONE);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_SetToIndexNoneClearsStamp)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 10);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, 10);
	ClientRoot->ResetRecordedCallbacks();

	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, INDEX_NONE);
	UE_NET_ASSERT_EQ(Server->ReplicationSystem->GetServerFrameStamp(ServerRoot->NetRefHandle), INDEX_NONE);
	++ServerRoot->IntDWithOnRep;
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, INDEX_NONE);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_StateChangeCarriesLatestStamp)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 10);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	ClientRoot->ResetRecordedCallbacks();

	// Only the last stamp set before the send is replicated.
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 11);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 100000);
	++ServerRoot->IntDWithOnRep;
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, 100000);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenPostNetReceive, 100000);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_StampAloneSendsNothing)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 10);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	ClientRoot->ResetRecordedCallbacks();

	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 20);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientRoot->PostNetReceiveCount, 0);
	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 0);

	++ServerRoot->IntDWithOnRep;
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, 20);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_SubObjectsReceiveRootStamp)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	UTestReplicatedObjectWithCallbackOrder* ServerSubObject = CreateServerSubObject(ServerRoot);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 7);
	ServerSubObject->ClientRPC_Record();
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UTestReplicatedObjectWithCallbackOrder* ClientSubObject = GetClientObject(Client, ServerSubObject);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	UE_NET_ASSERT_FALSE(ClientObjectDataHasServerFrameStamp(Client, ServerSubObject->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientSubObject->ServerFrameStampWhenNetInit, 7);
	UE_NET_ASSERT_EQ(ClientSubObject->ServerFrameStampWhenRepNotify, 7);
	UE_NET_ASSERT_EQ(ClientSubObject->ServerFrameStampWhenClientRPC, 7);

	ClientRoot->ResetRecordedCallbacks();
	ClientSubObject->ResetRecordedCallbacks();

	// Only the subobject has dirty state, so it carries the root's stamp.
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 8);
	++ServerSubObject->IntDWithOnRep;
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 0);
	UE_NET_ASSERT_EQ(ClientSubObject->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientSubObject->ServerFrameStampWhenRepNotify, 8);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_SubObjectsAfterTheFirstReceiveItsStamp)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	UTestReplicatedObjectWithCallbackOrder* ServerFirstSubObject = CreateServerSubObject(ServerRoot);
	UTestReplicatedObjectWithCallbackOrder* ServerSecondSubObject = CreateServerSubObject(ServerRoot);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UTestReplicatedObjectWithCallbackOrder* ClientFirstSubObject = GetClientObject(Client, ServerFirstSubObject);
	UTestReplicatedObjectWithCallbackOrder* ClientSecondSubObject = GetClientObject(Client, ServerSecondSubObject);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_NE(ClientFirstSubObject, nullptr);
	UE_NET_ASSERT_NE(ClientSecondSubObject, nullptr);

	ClientRoot->ResetRecordedCallbacks();
	ClientFirstSubObject->ResetRecordedCallbacks();
	ClientSecondSubObject->ResetRecordedCallbacks();

	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 9);
	++ServerFirstSubObject->IntDWithOnRep;
	++ServerSecondSubObject->IntDWithOnRep;
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 0);
	UE_NET_ASSERT_EQ(ClientFirstSubObject->ServerFrameStampWhenRepNotify, 9);
	UE_NET_ASSERT_EQ(ClientSecondSubObject->ServerFrameStampWhenRepNotify, 9);

	ClientFirstSubObject->ResetRecordedCallbacks();
	ClientSecondSubObject->ResetRecordedCallbacks();

	// The first subobject is not written, so the second one carries the stamp.
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 10);
	++ServerSecondSubObject->IntDWithOnRep;
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFirstSubObject->RepNotifyCount, 0);
	UE_NET_ASSERT_EQ(ClientSecondSubObject->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientSecondSubObject->ServerFrameStampWhenRepNotify, 10);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_StampIsPerRootObject)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerStampedRoot = CreateServerRootObject(Client, true);
	UTestReplicatedObjectWithCallbackOrder* ServerUnstampedRoot = CreateServerRootObject(Client, false);
	UTestReplicatedObjectWithCallbackOrder* ServerOtherStampedRoot = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetServerFrameStamp(ServerStampedRoot->NetRefHandle, 3);
	Server->ReplicationSystem->SetServerFrameStamp(ServerOtherStampedRoot->NetRefHandle, 5);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientStampedRoot = GetClientObject(Client, ServerStampedRoot);
	UTestReplicatedObjectWithCallbackOrder* ClientUnstampedRoot = GetClientObject(Client, ServerUnstampedRoot);
	UTestReplicatedObjectWithCallbackOrder* ClientOtherStampedRoot = GetClientObject(Client, ServerOtherStampedRoot);
	UE_NET_ASSERT_NE(ClientStampedRoot, nullptr);
	UE_NET_ASSERT_NE(ClientUnstampedRoot, nullptr);
	UE_NET_ASSERT_NE(ClientOtherStampedRoot, nullptr);

	UE_NET_ASSERT_EQ(ClientStampedRoot->ServerFrameStampWhenRepNotify, 3);
	UE_NET_ASSERT_EQ(ClientUnstampedRoot->ServerFrameStampWhenRepNotify, INDEX_NONE);
	UE_NET_ASSERT_EQ(ClientOtherStampedRoot->ServerFrameStampWhenRepNotify, 5);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_SurvivesQueuedBatch)
{
	FReplicationSystemTestClient* Client = CreateClient();

	// Packet 1: parent only.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Packet 2: stamped child with a creation dependency on the parent.
	UTestReplicatedObjectWithCallbackOrder* ServerChild = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetServerFrameStamp(ServerChild->NetRefHandle, 55);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// The child batch is queued on the client until the parent exists.
	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_EQ(GetClientObject(Client, ServerChild), nullptr);
	UE_NET_ASSERT_NE(0, GetClientPendingBatchCount(Client));

	// The stamp must be the one that was queued, not a later one.
	Server->ReplicationSystem->SetServerFrameStamp(ServerChild->NetRefHandle, 66);

	UTestReplicatedObjectWithCallbackOrder* ClientChild = nullptr;
	for (int32 RetryIt = 0; RetryIt < 4 && ClientChild == nullptr; ++RetryIt)
	{
		Server->UpdateAndSend({Client});
		ClientChild = GetClientObject(Client, ServerChild);
	}

	UE_NET_ASSERT_NE(ClientChild, nullptr);
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_EQ(ClientChild->NetInitCount, 1);
	UE_NET_ASSERT_EQ(ClientChild->ServerFrameStampWhenNetInit, 55);
	UE_NET_ASSERT_EQ(ClientChild->ServerFrameStampWhenRepNotify, 55);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_DeltaCompressedObject)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetDeltaCompressionStatus(ServerRoot->NetRefHandle, ENetObjectDeltaCompressionStatus::Allow);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 1);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, 1);

	for (int32 ServerFrame = 2; ServerFrame < 6; ++ServerFrame)
	{
		Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, ServerFrame);
		++ServerRoot->IntDWithOnRep;
		Server->UpdateAndSend({Client});

		UE_NET_ASSERT_EQ(ClientRoot->IntDWithOnRep, ServerRoot->IntDWithOnRep);
		UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, ServerFrame);
	}
}

// The stamp is read when a batch is written, so a resent state carries the stamp current at the time of the resend.
UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_ResendCarriesCurrentStamp)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	ClientRoot->ResetRecordedCallbacks();

	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 5);
	++ServerRoot->IntDWithOnRep;
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, DoNotDeliverPacket);
	Server->PostSendUpdate();

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 0);

	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 6);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->IntDWithOnRep, ServerRoot->IntDWithOnRep);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, 6);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_TearOffCarriesStamp)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	ClientRoot->ResetRecordedCallbacks();

	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 9);
	++ServerRoot->IntDWithOnRep;
	Server->ReplicationBridge->EndReplication(ServerRoot, EEndReplicationFlags::TearOff);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->IntDWithOnRep, ServerRoot->IntDWithOnRep);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, 9);
}

// Clients latched the trait at creation, so restarting a pending async stop with a different trait must not change what is written.
UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_AsyncStopRestartKeepsTrait)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerUnstampedRoot = CreateServerRootObject(Client, false);
	UTestReplicatedObjectWithCallbackOrder* ServerStampedRoot = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetServerFrameStamp(ServerStampedRoot->NetRefHandle, 3);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientUnstampedRoot = GetClientObject(Client, ServerUnstampedRoot);
	UTestReplicatedObjectWithCallbackOrder* ClientStampedRoot = GetClientObject(Client, ServerStampedRoot);
	UE_NET_ASSERT_NE(ClientUnstampedRoot, nullptr);
	UE_NET_ASSERT_NE(ClientStampedRoot, nullptr);

	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);
		FTestEnsureScope EnsureScope;

		UObjectReplicationBridge::FRootObjectReplicationParams StampedParams;
		StampedParams.bReplicateServerFrameStamp = true;
		Server->ReplicationBridge->EndReplication(ServerUnstampedRoot, EEndReplicationFlags::AllowAsyncStopReplication | EEndReplicationFlags::Destroy);
		Server->ReplicationBridge->BeginReplication(ServerUnstampedRoot, StampedParams);

		UObjectReplicationBridge::FRootObjectReplicationParams UnstampedParams;
		Server->ReplicationBridge->EndReplication(ServerStampedRoot, EEndReplicationFlags::AllowAsyncStopReplication | EEndReplicationFlags::Destroy);
		Server->ReplicationBridge->BeginReplication(ServerStampedRoot, UnstampedParams);
	}

	UE_NET_ASSERT_FALSE(Server->ReplicationBridge->IsPendingStopReplication(ServerUnstampedRoot->NetRefHandle));
	UE_NET_ASSERT_FALSE(Server->ReplicationBridge->IsPendingStopReplication(ServerStampedRoot->NetRefHandle));
	UE_NET_ASSERT_EQ(Server->ReplicationSystem->GetServerFrameStamp(ServerUnstampedRoot->NetRefHandle), INDEX_NONE);
	UE_NET_ASSERT_EQ(Server->ReplicationSystem->GetServerFrameStamp(ServerStampedRoot->NetRefHandle), 3);

	ClientUnstampedRoot->ResetRecordedCallbacks();
	ClientStampedRoot->ResetRecordedCallbacks();
	++ServerUnstampedRoot->IntDWithOnRep;
	++ServerStampedRoot->IntDWithOnRep;
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(GetClientObject(Client, ServerUnstampedRoot), ClientUnstampedRoot);
	UE_NET_ASSERT_EQ(GetClientObject(Client, ServerStampedRoot), ClientStampedRoot);
	UE_NET_ASSERT_EQ(ClientUnstampedRoot->IntDWithOnRep, ServerUnstampedRoot->IntDWithOnRep);
	UE_NET_ASSERT_EQ(ClientStampedRoot->IntDWithOnRep, ServerStampedRoot->IntDWithOnRep);
	UE_NET_ASSERT_EQ(ClientUnstampedRoot->ServerFrameStampWhenRepNotify, INDEX_NONE);
	UE_NET_ASSERT_EQ(ClientStampedRoot->ServerFrameStampWhenRepNotify, 3);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_NotRelevantObjectKeepsItsStampUntilRelevant)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRelevantRoot = CreateServerRootObject(Client, true);
	UTestReplicatedObjectWithCallbackOrder* ServerNotRelevantRoot = CreateServerRootObject(Client, true);

	const FNetObjectGroupHandle GroupHandle = Server->ReplicationSystem->CreateGroup(NAME_None);
	Server->ReplicationSystem->AddToGroup(GroupHandle, ServerNotRelevantRoot->NetRefHandle);
	Server->ReplicationSystem->AddExclusionFilterGroup(GroupHandle);
	Server->ReplicationSystem->SetGroupFilterStatus(GroupHandle, Client->ConnectionIdOnServer, ENetFilterStatus::Disallow);

	Server->ReplicationSystem->SetServerFrameStamp(ServerRelevantRoot->NetRefHandle, 10);
	Server->ReplicationSystem->SetServerFrameStamp(ServerNotRelevantRoot->NetRefHandle, 20);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRelevantRoot = GetClientObject(Client, ServerRelevantRoot);
	UE_NET_ASSERT_NE(ClientRelevantRoot, nullptr);
	UE_NET_ASSERT_EQ(GetClientObject(Client, ServerNotRelevantRoot), nullptr);
	UE_NET_ASSERT_EQ(ClientRelevantRoot->ServerFrameStampWhenNetInit, 10);
	UE_NET_ASSERT_EQ(ClientRelevantRoot->ServerFrameStampWhenRepNotify, 10);

	ClientRelevantRoot->ResetRecordedCallbacks();
	Server->ReplicationSystem->SetServerFrameStamp(ServerRelevantRoot->NetRefHandle, 30);
	++ServerRelevantRoot->IntDWithOnRep;
	Server->ReplicationSystem->SetGroupFilterStatus(GroupHandle, Client->ConnectionIdOnServer, ENetFilterStatus::Allow);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientNotRelevantRoot = GetClientObject(Client, ServerNotRelevantRoot);
	UE_NET_ASSERT_NE(ClientNotRelevantRoot, nullptr);
	UE_NET_ASSERT_EQ(ClientNotRelevantRoot->ServerFrameStampWhenNetInit, 20);
	UE_NET_ASSERT_EQ(ClientNotRelevantRoot->ServerFrameStampWhenPostNetReceive, 20);
	UE_NET_ASSERT_EQ(ClientNotRelevantRoot->ServerFrameStampWhenRepNotify, 20);

	UE_NET_ASSERT_EQ(ClientRelevantRoot->IntDWithOnRep, ServerRelevantRoot->IntDWithOnRep);
	UE_NET_ASSERT_EQ(ClientRelevantRoot->ServerFrameStampWhenPostNetReceive, 30);
	UE_NET_ASSERT_EQ(ClientRelevantRoot->ServerFrameStampWhenRepNotify, 30);
}

UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_SetOnObjectWithoutStampIsIgnored)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerUnstampedRoot = CreateServerRootObject(Client, false);
	UTestReplicatedObjectWithCallbackOrder* ServerStampedRoot = CreateServerRootObject(Client, true);
	UTestReplicatedObjectWithCallbackOrder* ServerSubObject = CreateServerSubObject(ServerStampedRoot);

	// The ensure fires once per process, so its count is not asserted.
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		FTestEnsureScope EnsureScope;
		Server->ReplicationSystem->SetServerFrameStamp(ServerUnstampedRoot->NetRefHandle, 1);
		Server->ReplicationSystem->SetServerFrameStamp(ServerSubObject->NetRefHandle, 1);
	}

	UE_NET_ASSERT_EQ(Server->ReplicationSystem->GetServerFrameStamp(ServerUnstampedRoot->NetRefHandle), INDEX_NONE);
	UE_NET_ASSERT_EQ(Server->ReplicationSystem->GetServerFrameStamp(ServerSubObject->NetRefHandle), INDEX_NONE);
}

// The stamp can ride on the destroy of a subobject the client never created, which the client does not dispatch.
UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_SurvivesDestroyOfUnconfirmedSubObject)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	UTestReplicatedObjectWithCallbackOrder* ServerSubObject = CreateServerSubObject(ServerRoot);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientSubObject = GetClientObject(Client, ServerSubObject);
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	ClientSubObject->ResetRecordedCallbacks();

	// Inserted at the start so its destroy is written before ServerSubObject's state.
	UObjectReplicationBridge::FSubObjectReplicationParams UnconfirmedParams;
	UnconfirmedParams.RootObjectHandle = ServerRoot->NetRefHandle;
	UnconfirmedParams.InsertionOrder = ESubObjectInsertionOrder::InsertAtStart;
	UTestReplicatedObjectWithCallbackOrder* ServerUnconfirmedSubObject = Server->CreateSubObjectWithParams<UTestReplicatedObjectWithCallbackOrder>(UnconfirmedParams);
	ServerUnconfirmedSubObject->InitAsServerObject(Server->GetReplicationSystem(), ServerRoot);
	const FNetRefHandle UnconfirmedSubObjectHandle = ServerUnconfirmedSubObject->NetRefHandle;
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	Server->DestroyObject(ServerUnconfirmedSubObject);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 77);
	++ServerSubObject->IntDWithOnRep;
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_EQ(Client->GetReplicationBridge()->GetReplicatedObject(UnconfirmedSubObjectHandle), nullptr);
	UE_NET_ASSERT_EQ(ClientSubObject->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientSubObject->IntDWithOnRep, ServerSubObject->IntDWithOnRep);
	UE_NET_ASSERT_EQ(ClientSubObject->ServerFrameStampWhenRepNotify, 77);
}

// State applied once its references resolve keeps the stamp it arrived with, even after a newer root batch that does not include it.
UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_LateResolvedStateKeepsItsStamp)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	UTestReplicatedObjectWithCallbackOrder* ServerSubObject = CreateServerSubObject(ServerRoot);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 10);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UTestReplicatedObjectWithCallbackOrder* ClientSubObject = GetClientObject(Client, ServerSubObject);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	ClientRoot->ResetRecordedCallbacks();
	ClientSubObject->ResetRecordedCallbacks();

	// The referenced object's batch is queued on the client until its parent, whose packet is lost, exists.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	UTestReplicatedIrisObject* ServerReferencedObject = Server->CreateObject(0, 0);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerReferencedObject->NetRefHandle);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 20);
	ServerRoot->ObjectRef = ServerReferencedObject;
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_EQ(ClientRoot->ObjectRef.Get(), nullptr);

	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 30);
	++ServerSubObject->IntDWithOnRep;

	// Unrelated state replicates alongside, so a later receive applies the state once its reference resolves.
	UTestReplicatedIrisObject* ServerTrafficObject = Server->CreateObject(0, 0);
	for (int32 RetryIt = 0; RetryIt < 4 && ClientRoot->ObjectRef == nullptr; ++RetryIt)
	{
		++ServerTrafficObject->IntA;
		Server->UpdateAndSend({Client});
	}

	UObject* ClientReferencedObject = Client->GetReplicationBridge()->GetReplicatedObject(ServerReferencedObject->NetRefHandle);
	UE_NET_ASSERT_NE(ClientReferencedObject, nullptr);
	UE_NET_ASSERT_EQ(ClientRoot->ObjectRef.Get(), ClientReferencedObject);
	UE_NET_ASSERT_EQ(ClientRoot->ObjectRefWhenRepNotify.Get(), ClientReferencedObject);
	UE_NET_ASSERT_EQ(ClientSubObject->ServerFrameStampWhenRepNotify, 30);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenObjectRefRepNotify, 20);
}

// A reliable RPC held back on an unresolved reference loses the stamp of the batch it arrived in.
UE_NET_TEST_FIXTURE(FServerFrameStampTestFixture, ServerFrameStamp_DelayedReliableRPCLosesItsStamp)
{
	IConsoleVariable* DelayUnmappedRPCs = IConsoleManager::Get().FindConsoleVariable(TEXT("net.DelayUnmappedRPCs"));
	UE_NET_ASSERT_NE(DelayUnmappedRPCs, nullptr);
	const int32 PrevDelayUnmappedRPCs = DelayUnmappedRPCs->GetInt();
	DelayUnmappedRPCs->Set(1, ECVF_SetByCode);
	ON_SCOPE_EXIT
	{
		DelayUnmappedRPCs->Set(PrevDelayUnmappedRPCs, ECVF_SetByCode);
	};

	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 10);
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	ClientRoot->ResetRecordedCallbacks();

	// The referenced object's batch is queued on the client until its parent, whose packet is lost, exists.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	UTestReplicatedIrisObject* ServerReferencedObject = Server->CreateObject(0, 0);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerReferencedObject->NetRefHandle);
	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 20);
	++ServerRoot->IntDWithOnRep;
	ServerRoot->ClientRPC_RecordWithObject(ServerReferencedObject);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, 20);
	UE_NET_ASSERT_EQ(ClientRoot->ClientRPCCount, 0);

	Server->ReplicationSystem->SetServerFrameStamp(ServerRoot->NetRefHandle, 30);
	++ServerRoot->IntDWithOnRep;

	// Unrelated state replicates alongside, so a later receive releases the held RPC once its reference resolves.
	UTestReplicatedIrisObject* ServerTrafficObject = Server->CreateObject(0, 0);
	for (int32 RetryIt = 0; RetryIt < 4 && ClientRoot->ClientRPCCount == 0; ++RetryIt)
	{
		++ServerTrafficObject->IntA;
		Server->UpdateAndSend({Client});
	}

	UE_NET_ASSERT_NE(Client->GetReplicationBridge()->GetReplicatedObject(ServerReferencedObject->NetRefHandle), nullptr);
	UE_NET_ASSERT_EQ(GetClientPendingBatchCount(Client), 0);
	UE_NET_ASSERT_EQ(ClientRoot->ClientRPCCount, 1);
	UE_NET_ASSERT_NE(ClientRoot->ObjectWhenClientRPC.Get(), nullptr);
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenRepNotify, 30);
	// TODO: Expect 20, the stamp of the batch the RPC arrived in, once queued attachments keep their stamp.
	UE_NET_ASSERT_EQ(ClientRoot->ServerFrameStampWhenClientRPC, INDEX_NONE);
}

}
