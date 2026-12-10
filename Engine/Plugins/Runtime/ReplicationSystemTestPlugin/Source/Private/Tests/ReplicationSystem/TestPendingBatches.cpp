// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReplicationSystemServerClientTestFixture.h"
#include "Iris/IrisConfig.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationConnections.h"
#include "Iris/ReplicationSystem/ReplicationReader.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "HAL/IConsoleManager.h"
#include "Net/Core/Connection/NetEnums.h"

namespace UE::Net::Private
{

#if UE_NET_ASYNCLOADING_DEBUG

// Returns the number of pending batches in the client connection's PendingBatchHolder, or -1 if the connection or its reader cannot be reached.
static int32 GetClientPendingBatchCount(FReplicationSystemTestClient* Client)
{
	const FReplicationSystemInternal* Internal = Client->GetReplicationSystem()->GetReplicationSystemInternal();
	const FReplicationConnection* Connection = Internal->GetConnections().GetConnection(Client->LocalConnectionId);
	return Connection && Connection->ReplicationReader ? Connection->ReplicationReader->GetPendingBatchCount() : -1;
}

// Returns the number of queued data chunks in the pending batch owned by BatchOwnerHandle, or -1 if the connection or its reader cannot be reached.
static int32 GetClientQueuedDataChunkCount(FReplicationSystemTestClient* Client, FNetRefHandle BatchOwnerHandle)
{
	const FReplicationSystemInternal* Internal = Client->GetReplicationSystem()->GetReplicationSystemInternal();
	const FReplicationConnection* Connection = Internal->GetConnections().GetConnection(Client->LocalConnectionId);
	return Connection && Connection->ReplicationReader ? Connection->ReplicationReader->GetQueuedDataChunkCount(BatchOwnerHandle) : -1;
}

// A queued creation chunk whose instantiation fails can be skipped when the server has already ended replication for the
// object: the client must not report ReplicationDisabled and must be able to instantiate the object if it is re-created.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PendingBatch_StaleCreationChunkWithQueuedEndReplicationIsNotReportedAsError)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	FReplicationSystemTestClient* Client = CreateClient();

	// Create an object that will fail to instantiate on the client.
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);
	ServerObject->bForceFailToInstantiateOnRemote = true;

	// Force it to stall on async loading so its creation batch is queued on the client
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerObject->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});

	// Verify that the object is not created and is queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	// Filter the object out so the server ends replication while the creation batch is still queued
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerObject->NetRefHandle);

	Server->UpdateAndSend({Client});

	// Remove the loading stall and process queued batches. The stale creation chunk fails to instantiate,
	// but the failure is ignored because the object has been filtered.
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Client->NetUpdate();
		Client->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_FALSE(Client->GetReplicationBridge()->SentNetRefHandleErrors.Contains(ENetRefHandleError::ReplicationDisabled));

	// Filter the object back in and let it instantiate to verify the client fully recovered
	ReplicationSystem->RemoveFromGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerObject->NetRefHandle);
	ServerObject->bForceFailToInstantiateOnRemote = false;

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) != nullptr);
}

// A queued creation chunk whose instantiation fails without a queued end-replication chunk behind it is a genuine
// error: the server still considers the object replicated, so the client must report ReplicationDisabled.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PendingBatch_FailedCreationChunkWithoutQueuedEndReplicationIsReportedAsError)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	FReplicationSystemTestClient* Client = CreateClient();

	// Create an object that will fail to instantiate on the client.
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);
	ServerObject->bForceFailToInstantiateOnRemote = true;

	// Force it to stall on async loading so its creation batch is queued on the client
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerObject->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});

	// Verify that the object is not created and is queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	// Remove the loading stall and process queued batches. The creation chunk fails to instantiate and,
	// with no end-replication chunk queued behind it, the failure is reported.
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Client->NetUpdate();
		Client->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->SentNetRefHandleErrors.Contains(ENetRefHandleError::ReplicationDisabled));
}

// An end-replication chunk queued ahead of a failing creation chunk must not suppress the failure: the chunks
// describe the object being destroyed and then re-created, so a failure to instantiate the re-created object is
// genuine and the client must report ReplicationDisabled.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PendingBatch_FailedRecreationChunkAfterQueuedEndReplicationIsReportedAsError)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	FReplicationSystemTestClient* Client = CreateClient();

	// Create an object that will fail to instantiate on the client.
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);
	ServerObject->bForceFailToInstantiateOnRemote = true;

	// Force it to stall on async loading so its creation batch is queued on the client
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerObject->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});

	// Verify that the object is not created and is queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	// Filter the object out so the server ends replication, then back in so it re-sends creation info. The batch
	// now holds the first creation chunk, the end-replication chunk and the re-creation chunk, in that order.
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerObject->NetRefHandle);

	Server->UpdateAndSend({Client});

	ReplicationSystem->RemoveFromGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerObject->NetRefHandle);

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	// Remove the loading stall and process queued batches. The first creation chunk's failure is suppressed by the
	// end-replication chunk behind it, but the re-creation chunk's failure is reported.
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Client->NetUpdate();
		Client->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->SentNetRefHandleErrors.Contains(ENetRefHandleError::ReplicationDisabled));

	// Exactly one error must be reported: the suppressed first creation chunk must not add a second one
	UE_NET_ASSERT_EQ(1, Client->GetReplicationBridge()->SentNetRefHandleErrors.Num());
}

// A queued creation chunk whose subobject fails to instantiate can be skipped when the server has already ended
// replication for the root object: the client must not report ReplicationDisabled and must be able to instantiate
// both objects if they are re-created.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PendingBatch_StaleSubObjectCreationChunkWithQueuedEndReplicationIsNotReportedAsError)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	FReplicationSystemTestClient* Client = CreateClient();

	// Create an object with a subobject that will fail to instantiate on the client.
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerSubObject = Server->CreateSubObject(ServerObject->NetRefHandle, 0, 0);
	ServerSubObject->bForceFailToInstantiateOnRemote = true;

	// Force the root object to stall on async loading so the creation batch holding both objects is queued on the client
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerObject->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});

	// Verify that the objects are not created and are queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	// Filter the root object out so the server ends replication while the creation batch is still queued
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerObject->NetRefHandle);

	Server->UpdateAndSend({Client});

	// The batch must now hold the creation chunk and the end-replication chunk
	UE_NET_ASSERT_EQ(2, GetClientQueuedDataChunkCount(Client, ServerObject->NetRefHandle));

	// Remove the loading stall and process queued batches. The stale creation chunk fails to instantiate the subobject,
	// but the failure is ignored because the root object has been filtered.
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Client->NetUpdate();
		Client->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_FALSE(Client->GetReplicationBridge()->SentNetRefHandleErrors.Contains(ENetRefHandleError::ReplicationDisabled));

	// The root object instantiated by the stale creation chunk must have been destroyed by the queued end-replication chunk
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) == nullptr);

	// Filter the root object back in and let both objects instantiate to verify the client fully recovered
	ReplicationSystem->RemoveFromGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerObject->NetRefHandle);
	ServerSubObject->bForceFailToInstantiateOnRemote = false;

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) != nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle) != nullptr);
}

// A queued creation chunk whose subobject fails to instantiate without a queued end-replication chunk behind it is a
// genuine error: the server still considers the subobject replicated, so the client must report ReplicationDisabled.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PendingBatch_FailedSubObjectCreationChunkWithoutQueuedEndReplicationIsReportedAsError)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	FReplicationSystemTestClient* Client = CreateClient();

	// Create an object with a subobject that will fail to instantiate on the client.
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerSubObject = Server->CreateSubObject(ServerObject->NetRefHandle, 0, 0);
	ServerSubObject->bForceFailToInstantiateOnRemote = true;

	// Force the root object to stall on async loading so the creation batch holding both objects is queued on the client
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerObject->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});

	// Verify that the objects are not created and are queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	// Remove the loading stall and process queued batches. The subobject fails to instantiate and, with no
	// end-replication chunk queued behind it, the failure is reported.
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Client->NetUpdate();
		Client->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->SentNetRefHandleErrors.Contains(ENetRefHandleError::ReplicationDisabled));
	UE_NET_ASSERT_EQ(1, Client->GetReplicationBridge()->SentNetRefHandleErrors.Num());

	// The root object must have instantiated: only the subobject failed
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) != nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle) == nullptr);
}

// An end-replication chunk queued ahead of a creation chunk with a failing subobject must not suppress the failure:
// the chunks describe the objects being destroyed and then re-created, so a failure to instantiate the re-created
// subobject is genuine and the client must report ReplicationDisabled.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PendingBatch_FailedSubObjectRecreationChunkAfterQueuedEndReplicationIsReportedAsError)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	FReplicationSystemTestClient* Client = CreateClient();

	// Create an object with a subobject that will fail to instantiate on the client.
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerSubObject = Server->CreateSubObject(ServerObject->NetRefHandle, 0, 0);
	ServerSubObject->bForceFailToInstantiateOnRemote = true;

	// Force the root object to stall on async loading so the creation batch holding both objects is queued on the client
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerObject->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});

	// Verify that the objects are not created and are queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	// Filter the root object out so the server ends replication, then back in so it re-sends creation info. The batch
	// now holds the first creation chunk, the end-replication chunk and the re-creation chunk, in that order.
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerObject->NetRefHandle);

	Server->UpdateAndSend({Client});

	ReplicationSystem->RemoveFromGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerObject->NetRefHandle);

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_EQ(3, GetClientQueuedDataChunkCount(Client, ServerObject->NetRefHandle));

	// Remove the loading stall and process queued batches. The first creation chunk's failure is suppressed by the
	// end-replication chunk behind it, but the re-creation chunk's failure is reported.
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Client->NetUpdate();
		Client->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->SentNetRefHandleErrors.Contains(ENetRefHandleError::ReplicationDisabled));

	// Exactly one error must be reported: the suppressed first creation chunk must not add a second one
	UE_NET_ASSERT_EQ(1, Client->GetReplicationBridge()->SentNetRefHandleErrors.Num());

	// The re-created root object must have instantiated: only the subobject failed
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) != nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle) == nullptr);
}

// A queued creation chunk whose subobject fails to instantiate can be skipped when the server has already ended replication for the
// subobject: the client must not report ReplicationDisabled.
// $IRIS: $TODO: Suppress NetRefHandle errors for subobjects in this scenario & uncomment the commented assert in this test.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PendingBatch_FailedSubObjectCreationChunkWithQueuedSubObjectDestroyIsReportedAsError)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	FReplicationSystemTestClient* Client = CreateClient();

	// Create an object with a subobject that will fail to instantiate on the client.
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerSubObject = Server->CreateSubObject(ServerObject->NetRefHandle, 0, 0);
	ServerSubObject->bForceFailToInstantiateOnRemote = true;

	// Force the root object to stall on async loading so the creation batch holding both objects is queued on the client
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerObject->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});

	// Verify that the objects are not created and are queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	UE_NET_ASSERT_EQ(1, GetClientQueuedDataChunkCount(Client, ServerObject->NetRefHandle));

	// Destroy only the subobject on the server so its destroy is queued behind the failing creation chunk
	const FNetRefHandle ServerSubObjectHandle = ServerSubObject->NetRefHandle;
	Server->DestroyObject(ServerSubObject);

	Server->UpdateAndSend({Client});

	// The batch must now hold the creation chunk and a regular data chunk carrying the subobject destroy
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));
	UE_NET_ASSERT_EQ(2, GetClientQueuedDataChunkCount(Client, ServerObject->NetRefHandle));

	// Remove the loading stall and process queued batches.
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);
	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Client->NetUpdate();
		Client->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
	// $IRIS: $TODO: Suppress NetRefHandle errors for subobjects in this scenario.
	//UE_NET_ASSERT_FALSE(Client->GetReplicationBridge()->SentNetRefHandleErrors.Contains(ENetRefHandleError::ReplicationDisabled));

	// The root object must have instantiated: only the subobject failed
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle) != nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObjectHandle) == nullptr);
}

#endif

} // namespace UE::Net::Private
