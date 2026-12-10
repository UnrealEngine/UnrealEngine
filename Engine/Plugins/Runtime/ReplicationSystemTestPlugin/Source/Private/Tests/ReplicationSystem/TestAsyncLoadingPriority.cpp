// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReplicationSystemServerClientTestFixture.h"
#include "Containers/ArrayView.h"
#include "Iris/IrisConfig.h"
#include "Iris/ReplicationSystem/ObjectReferenceTypes.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationConnections.h"
#include "Iris/ReplicationSystem/ReplicationReader.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "HAL/IConsoleManager.h"

namespace UE::Net::Private
{

#if UE_NET_ASYNCLOADING_DEBUG

static EIrisAsyncLoadingPriority GetClientPendingBatchPriority(FReplicationSystemTestClient* Client, FNetRefHandle BatchOwnerHandle)
{
	const FReplicationSystemInternal* Internal = Client->GetReplicationSystem()->GetReplicationSystemInternal();
	const FReplicationConnection* Connection = Internal->GetConnections().GetConnection(Client->LocalConnectionId);
	return Connection && Connection->ReplicationReader ? Connection->ReplicationReader->GetPendingBatchAsyncLoadingPriority(BatchOwnerHandle) : EIrisAsyncLoadingPriority::Invalid;
}

static void SetTestObjectAsyncLoadingPriority(FReplicationSystemTestServer* Server, EIrisAsyncLoadingPriority Priority, bool bOwnerUsesVeryHighAsyncLoadingPriority)
{
	const FName ClassPathName(UTestReplicatedIrisObject::StaticClass()->GetPathName());
	FAsyncLoadingSimulator::SetClassAsyncLoadingPriority(Server->GetReplicationBridge(), ClassPathName, Priority, bOwnerUsesVeryHighAsyncLoadingPriority);
}

static UTestReplicatedIrisObject* CreateStalledObject(FReplicationSystemTestServer* Server, TConstArrayView<FReplicationSystemTestClient*> Clients, uint32 OwningConnectionId = UE::Net::InvalidConnectionId)
{
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);

	if (OwningConnectionId != UE::Net::InvalidConnectionId)
	{
		Server->ReplicationSystem->SetOwningNetConnection(ServerObject->NetRefHandle, OwningConnectionId);
	}

	for (FReplicationSystemTestClient* Client : Clients)
	{
		UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerObject->NetRefHandle);
	}

	return ServerObject;
}

// The owner override is chosen per connection, so one object replicating to two connections in the same tick can be given two different priorities
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, AsyncLoadingPriority_OwnerPriorityAppliesOnlyToOwningConnection)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	SetTestObjectAsyncLoadingPriority(Server, EIrisAsyncLoadingPriority::High, /*bOwnerUsesVeryHighAsyncLoadingPriority*/ true);

	FReplicationSystemTestClient* OwningClient = CreateClient();
	FReplicationSystemTestClient* OtherClient = CreateClient();

	UTestReplicatedIrisObject* ServerObject = CreateStalledObject(Server, {OwningClient, OtherClient}, OwningClient->ConnectionIdOnServer);

	Server->UpdateAndSend({OwningClient, OtherClient});

	UE_NET_ASSERT_EQ(EIrisAsyncLoadingPriority::VeryHigh, GetClientPendingBatchPriority(OwningClient, ServerObject->NetRefHandle));
	UE_NET_ASSERT_EQ(EIrisAsyncLoadingPriority::High, GetClientPendingBatchPriority(OtherClient, ServerObject->NetRefHandle));

	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(OwningClient->ReplicationBridge);
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(OtherClient->ReplicationBridge);
}

// A class configuring no owner override falls back to its ordinary priority, not to Default.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, AsyncLoadingPriority_OwnedObjectFallsBackToClassPriority)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	SetTestObjectAsyncLoadingPriority(Server, EIrisAsyncLoadingPriority::High, /*bOwnerUsesVeryHighAsyncLoadingPriority*/ false);

	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerObject = CreateStalledObject(Server, {Client}, Client->ConnectionIdOnServer);

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(EIrisAsyncLoadingPriority::High, GetClientPendingBatchPriority(Client, ServerObject->NetRefHandle));

	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
}

// The priority and the owner flag are resolved as a pair, so the most derived class with a config entry supplies both
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, AsyncLoadingPriority_ClassConfigIsResolvedAsAPair)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	FReplicationSystemTestClient* Client = CreateClient();

	// Only the base class is configured, so the derived test object inherits both of its values.
	FAsyncLoadingSimulator::SetClassAsyncLoadingPriority(Server->GetReplicationBridge(), FName(UReplicatedTestObject::StaticClass()->GetPathName()), EIrisAsyncLoadingPriority::Default, /*bOwnerUsesVeryHighAsyncLoadingPriority*/ true);

	UTestReplicatedIrisObject* InheritingObject = CreateStalledObject(Server, {Client}, Client->ConnectionIdOnServer);

	// Now give the derived class its own entry. It replaces both values, including the base's owner flag.
	SetTestObjectAsyncLoadingPriority(Server, EIrisAsyncLoadingPriority::High, /*bOwnerUsesVeryHighAsyncLoadingPriority*/ false);

	UTestReplicatedIrisObject* OverridingObject = CreateStalledObject(Server, {Client}, Client->ConnectionIdOnServer);

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(EIrisAsyncLoadingPriority::VeryHigh, GetClientPendingBatchPriority(Client, InheritingObject->NetRefHandle));
	UE_NET_ASSERT_EQ(EIrisAsyncLoadingPriority::High, GetClientPendingBatchPriority(Client, OverridingObject->NetRefHandle));

	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
}

#endif // UE_NET_ASYNCLOADING_DEBUG

} // namespace UE::Net::Private
