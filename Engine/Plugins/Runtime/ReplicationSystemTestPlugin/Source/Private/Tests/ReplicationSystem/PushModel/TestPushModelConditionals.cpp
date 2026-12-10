// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"

#if WITH_PUSH_MODEL

namespace UE::Net::Private
{

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ConditionalOwnerOnlyMarkedValueReplicatesOnlyToOwner)
{
	FReplicationSystemTestClient* NonOwnerClient = GetClient();
	FReplicationSystemTestClient* OwnerClient = AddClient();

	UTestPushModelConditionalsObject* ServerObject = GetServer()->CreateObject<UTestPushModelConditionalsObject>();
	GetServer()->ReplicationSystem->SetOwningNetConnection(GetHandle(ServerObject), OwnerClient->ConnectionIdOnServer);
	UpdateAndSend();

	const UTestPushModelConditionalsObject* OwnerObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject, OwnerClient);
	const UTestPushModelConditionalsObject* NonOwnerObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject, NonOwnerClient);
	UE_NET_ASSERT_NE(OwnerObject, nullptr);
	UE_NET_ASSERT_NE(NonOwnerObject, nullptr);

	ServerObject->SetOwnerOnlyInt(1);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(OwnerObject->OwnerOnlyInt, 1);
	UE_NET_ASSERT_EQ(NonOwnerObject->OwnerOnlyInt, 0);

	ServerObject->OwnerOnlyInt = 2;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(OwnerObject->OwnerOnlyInt, 1);
	UE_NET_ASSERT_EQ(NonOwnerObject->OwnerOnlyInt, 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ConditionalSkipOwnerMarkedValueReplicatesOnlyToNonOwner)
{
	FReplicationSystemTestClient* NonOwnerClient = GetClient();
	FReplicationSystemTestClient* OwnerClient = AddClient();

	UTestPushModelConditionalsObject* ServerObject = GetServer()->CreateObject<UTestPushModelConditionalsObject>();
	GetServer()->ReplicationSystem->SetOwningNetConnection(GetHandle(ServerObject), OwnerClient->ConnectionIdOnServer);
	UpdateAndSend();

	const UTestPushModelConditionalsObject* OwnerObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject, OwnerClient);
	const UTestPushModelConditionalsObject* NonOwnerObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject, NonOwnerClient);
	UE_NET_ASSERT_NE(OwnerObject, nullptr);
	UE_NET_ASSERT_NE(NonOwnerObject, nullptr);

	ServerObject->SetSkipOwnerInt(1);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(NonOwnerObject->SkipOwnerInt, 1);
	UE_NET_ASSERT_EQ(OwnerObject->SkipOwnerInt, 0);

	ServerObject->SkipOwnerInt = 2;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(NonOwnerObject->SkipOwnerInt, 1);
	UE_NET_ASSERT_EQ(OwnerObject->SkipOwnerInt, 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ConditionalInitialOnlyUnmarkedValueNotSeenByLateJoiner)
{
	FReplicationSystemTestClient* FirstClient = GetClient();

	UTestPushModelConditionalsObject* ServerObject = GetServer()->CreateObject<UTestPushModelConditionalsObject>();
	UpdateAndSend();

	const UTestPushModelConditionalsObject* FirstClientObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject, FirstClient);
	UE_NET_ASSERT_NE(FirstClientObject, nullptr);

	ServerObject->InitialOnlyInt = 5;
	FReplicationSystemTestClient* ClientB = AddClient();
	UpdateAndSend();

	const UTestPushModelConditionalsObject* ClientBObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject, ClientB);
	UE_NET_ASSERT_NE(ClientBObject, nullptr);
	UE_NET_ASSERT_EQ(ClientBObject->InitialOnlyInt, 0);

	ServerObject->SetInitialOnlyInt(6);
	FReplicationSystemTestClient* ClientC = AddClient();
	UpdateAndSend();

	const UTestPushModelConditionalsObject* ClientCObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject, ClientC);
	UE_NET_ASSERT_NE(ClientCObject, nullptr);
	UE_NET_ASSERT_EQ(ClientCObject->InitialOnlyInt, 6);
	UE_NET_ASSERT_EQ(ClientBObject->InitialOnlyInt, 0);
	UE_NET_ASSERT_EQ(FirstClientObject->InitialOnlyInt, 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ConditionalInitialOrOwnerLateNonOwnerGetsMarkedValue)
{
	FReplicationSystemTestClient* OwnerClient = GetClient();
	FReplicationSystemTestClient* NonOwnerClient = AddClient();

	UTestReplicatedIrisPushModelObject* ServerObject = GetServer()->CreateObject<UTestReplicatedIrisPushModelObject>();
	ServerObject->SetInitialOrOwnerInt(13);
	GetServer()->ReplicationSystem->SetOwningNetConnection(GetHandle(ServerObject), OwnerClient->ConnectionIdOnServer);
	UpdateAndSend();

	const UTestReplicatedIrisPushModelObject* OwnerObject = GetClientObject<UTestReplicatedIrisPushModelObject>(ServerObject, OwnerClient);
	const UTestReplicatedIrisPushModelObject* NonOwnerObject = GetClientObject<UTestReplicatedIrisPushModelObject>(ServerObject, NonOwnerClient);
	UE_NET_ASSERT_NE(OwnerObject, nullptr);
	UE_NET_ASSERT_NE(NonOwnerObject, nullptr);
	UE_NET_ASSERT_EQ(OwnerObject->GetInitialOrOwnerInt(), 13);
	UE_NET_ASSERT_EQ(NonOwnerObject->GetInitialOrOwnerInt(), 13);

	ServerObject->SetInitialOrOwnerInt(26);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(OwnerObject->GetInitialOrOwnerInt(), 26);
	UE_NET_ASSERT_EQ(NonOwnerObject->GetInitialOrOwnerInt(), 13);

	FReplicationSystemTestClient* LateNonOwnerClient = AddClient();
	UpdateAndSend();

	const UTestReplicatedIrisPushModelObject* LateNonOwnerObject = GetClientObject<UTestReplicatedIrisPushModelObject>(ServerObject, LateNonOwnerClient);
	UE_NET_ASSERT_NE(LateNonOwnerObject, nullptr);
	UE_NET_ASSERT_EQ(LateNonOwnerObject->GetInitialOrOwnerInt(), 26);
	UE_NET_ASSERT_EQ(OwnerObject->GetInitialOrOwnerInt(), 26);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ConditionalCustomReEnableReplicatesCurrentValue)
{
	UTestPushModelConditionalsObject* ServerObject = GetServer()->CreateObject<UTestPushModelConditionalsObject>();
	UpdateAndSend();

	const UTestPushModelConditionalsObject* ClientObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetCustomIntConditionActive(false);
	ServerObject->SetCustomInt(5);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->CustomInt, 0);

	ServerObject->SetCustomIntConditionActive(true);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->CustomInt, 5);

	ServerObject->SetNoneInt(1);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->NoneInt, 1);
	UE_NET_ASSERT_EQ(ClientObject->CustomInt, 5);
}

}

#endif
