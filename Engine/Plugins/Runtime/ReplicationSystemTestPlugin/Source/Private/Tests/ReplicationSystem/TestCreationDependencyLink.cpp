// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReplicationSystemServerClientTestFixture.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/ReplicationSystem/ReplicationConnections.h"
#include "Iris/ReplicationSystem/ReplicationReader.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Logging/LogScopedVerbosityOverride.h"

namespace UE::Net::Private
{

// Returns the number of pending batches in the client connection's PendingBatchHolder, or -1 if the connection or its reader cannot be reached.
static int32 GetClientPendingBatchCount(FReplicationSystemTestClient* Client)
{
	const FReplicationSystemInternal* Internal = Client->GetReplicationSystem()->GetReplicationSystemInternal();
	const FReplicationConnection* Connection = Internal->GetConnections().GetConnection(Client->LocalConnectionId);
	return Connection && Connection->ReplicationReader ? Connection->ReplicationReader->GetPendingBatchCount() : -1;
}

// Verify that creation dependency link on broken parent blocks child from being instantiated
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_LinkBlocksChildWhenParentFailsToInstantiate)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);

	ServerParent->bForceFailToInstantiateOnRemote = true;

	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Server->NetUpdate();
		Server->SendAndDeliverTo(Client, true);
		Server->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UTestReplicatedIrisObject* ClientParent = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle));
	UTestReplicatedIrisObject* ClientChild = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle));

	UE_NET_ASSERT_TRUE(ClientParent == nullptr);
	UE_NET_ASSERT_TRUE(ClientChild == nullptr);
}

// Same setup as CreationDependencyLink_LinkBlocksChildWhenParentFailsToInstantiate, but filter parent in and out to simulate what could occur due to streaming and verify
// that we allow parent and child to be instantiated.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_ParentRecoversAfterFilterOutAndIn)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);

	ServerParent->bForceFailToInstantiateOnRemote = true;

	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	{
		UReplicatedTestObjectBridge::FSuppressCreateInstanceFailedEnsureScope SuppressEnsureScope(*Client->GetReplicationBridge());

		const ELogVerbosity::Type IrisLogVerbosity = UE_GET_LOG_VERBOSITY(LogIris);
		LogIris.SetVerbosity(ELogVerbosity::NoLogging);

		Server->NetUpdate();
		Server->SendAndDeliverTo(Client, true);
		Server->PostSendUpdate();

		LogIris.SetVerbosity(IrisLogVerbosity);
	}

	UE_NET_ASSERT_TRUE(Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle)) == nullptr);
	UE_NET_ASSERT_TRUE(Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle)) == nullptr);

	// Filter the parent out. After the next tick the client receives the scope removal and drops its
	// broken-state entry for the parent's handle.
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerParent->NetRefHandle);
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Filter the parent back in
	ReplicationSystem->RemoveFromGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerParent->NetRefHandle);
	ServerParent->bForceFailToInstantiateOnRemote = false;

	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	UTestReplicatedIrisObject* ClientParent = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle));
	UTestReplicatedIrisObject* ClientChild = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle));

	UE_NET_ASSERT_TRUE(ClientParent != nullptr);
	UE_NET_ASSERT_TRUE(ClientChild != nullptr);
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
}

// This tests a case where we previously leaked queued batches for child objects with filtered out parents that never reached client
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_ChildStuckPendingAfterPacketLossAndParentFilterChange)
{
	FReplicationSystemTestClient* Client = CreateClient();

	// Packet 1: parent only. Write and queue for delivery.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Packet 2: child only (with creation-dep link to parent). The parent is in
	// WaitOnCreateConfirmation at this point, so the writer doesn't re-send it; the child's batch
	// just references it via CreationDependentParents.
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Drop packet 1 (parent). Deliver packet 2 (child). Client now has the child's batch in
	// PendingBatchHolder waiting on a parent handle it has never seen.
	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);

	// Filter out parent, as it has no unverified data on the wire it will not replicate again to the client
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerParent->NetRefHandle);

	// Continue ticking. The server has nothing more to send; Without discard fix client would get stuck waiting for parent and never execute endreplication.
	for (int32 FrameIt = 0; FrameIt < 5; ++FrameIt)
	{
		Server->NetUpdate();
		Server->SendAndDeliverTo(Client, DeliverPacket);
		Server->PostSendUpdate();
	}

	// Parent never reaches the client; child is waiting on parent
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	// We expect pending batches to have been discarded
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
}

// This tests a case where we previously leaked queued batches for destroyed child objects with destroyed parents that never reached client
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_ChildDoesNotLeakQueuedBatchesIfDestroyedWhileWaitingOnParent)
{
	//LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::VeryVerbose);
	FReplicationSystemTestClient* Client = CreateClient();

	// Packet 1: parent only.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Packet 2: child only, with creation-dep link to the parent.
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Drop packet 1 (parent), deliver packet 2 (child).
	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	// We expect to be waiting for pending batches
	UE_NET_ASSERT_NE(0, GetClientPendingBatchCount(Client));

	// Destroy the parent on the server while the child waits on parent
	Server->DestroyObject(ServerParent);

	// Destroy the child on the server side
	Server->DestroyObject(ServerChild);

	// This will send endreplication for ServerChild
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
}

// Test case where we do not destroy child when destroying parent basically invalidating the parent creation dependency
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_ChildRestartsReplicationIfMissingParentDependecyIsRemoved)
{
	//LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::VeryVerbose);
	FReplicationSystemTestClient* Client = CreateClient();

	// Packet 1: parent only.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Packet 2: child only, with creation-dep link to the parent.
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Drop packet 1 (parent), deliver packet 2 (child).
	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	// We expect to be waiting for pending batches
	UE_NET_ASSERT_NE(0, GetClientPendingBatchCount(Client));

	// Destroy the parent on the server while the child is pending on clioent
	Server->DestroyObject(ServerParent);

	// This will send endreplication for ServerChild as it is filtered out with parent
	Server->UpdateAndSend({Client});

	// We expect pending batches to have been discarded
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));

	// This will restart replication of ServerChild as it will be picked up for scopeupdate again once the parent dependency link has been removed
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	// In this case we expect the child to have restarted replication
	UE_NET_ASSERT_FALSE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
}

// Same as CreationDependencyLink_ChildRestartsReplicationIfMissingParentDependecyIsRemoved, but the parent destroy is followed by empty UpdateAndSend({}) to verify that we properly pick up dirtied creationdependencies
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_ChildRestartsReplicationIfMissingParentDependecyIsRemovedAndDelayed)
{
	//LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::VeryVerbose);
	FReplicationSystemTestClient* Client = CreateClient();

	// Packet 1: parent only.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Packet 2: child only, with creation-dep link to the parent.
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Drop packet 1 (parent), deliver packet 2 (child).
	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	// We expect to be waiting for pending batches
	UE_NET_ASSERT_NE(0, GetClientPendingBatchCount(Client));

	// Destroy the parent on the server while the child is pending on client
	Server->DestroyObject(ServerParent);

	// Empty update to drive filtering changes
	Server->UpdateAndSend({});

	// Empty update to drive filtering changes
	Server->UpdateAndSend({});

	// Since parent is fully destroyed and creation dependency link has been invalidated, ServerChild is not longer blocked by filtering.
	// And since we did not send anything to client the object is still considered to be replicating, we do however expect the updated creation dependencies to be sent.
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	// Since we have destroyed the parent without destroying the child, batched data should now be executed.
	UE_NET_ASSERT_FALSE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
}

// Same as CreationDependencyLink_ChildRestartsReplicationIfMissingParentDependecyIsRemovedAndDelayed, but we also test dropping the packet only containing updated(cleared) creation dependencies
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_ChildRestartsReplicationIfMissingParentDependecyIsRemovedAndDropped)
{
	//LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::VeryVerbose);
	FReplicationSystemTestClient* Client = CreateClient();

	// Packet 1: parent only.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Packet 2: child only, with creation-dep link to the parent.
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);
	Server->NetUpdate();
	Server->SendTo(Client);
	Server->PostSendUpdate();

	// Drop packet 1 (parent), deliver packet 2 (child).
	Server->DeliverTo(Client, DoNotDeliverPacket);
	Server->DeliverTo(Client, DeliverPacket);

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	// We expect to be waiting for pending batches
	UE_NET_ASSERT_NE(0, GetClientPendingBatchCount(Client));

	// Destroy the parent on the server while the child is pending on client
	Server->DestroyObject(ServerParent);

	// Empty update to drive filtering changes
	Server->UpdateAndSend({});

	// Empty update to drive filtering changes
	Server->UpdateAndSend({});

	// Since parent is fully destroyed and creation dependency link has been invalidated, ServerChild is not longer blocked by filtering.
	// And since we did not send anything to client the object is still considered to be replicating, we do however expect the updated creation dependencies to be sent.

	// Drop a packet
	const bool bDeliverPacket = false;
	Server->UpdateAndSend({Client}, bDeliverPacket);

	// Send again to verify that we handled packet drop correctly.
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	// Since we have destroyed the parent without destroying the child, batched data should now be executed.
	UE_NET_ASSERT_FALSE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
}

// Test excentric test where we have an object that is blocked due to async loading and then adds a creation dependency link after the fact.
#if UE_NET_ASYNCLOADING_DEBUG
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_ChildBlockedByAsyncLoadingCanSetNewCreationDependency)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	//LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::VeryVerbose);
	FReplicationSystemTestClient* Client = CreateClient();

	// Create object to which we will later add a creationdependencylink
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);

	// Force it to stall on async loading 
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerChild->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});;

	// Verify that object is not created and is queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	UE_NET_ASSERT_NE(0, GetClientPendingBatchCount(Client));

	// Now create parent
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	// Add a late added creationdependency link
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});;

	// Remove the loading stall.
	UE::Net::Private::FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->ReplicationBridge);

	// Need to pump client to process queued batches
	Client->NetUpdate();
	Client->PostSendUpdate();

	// Objects should now exist.
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerParent->NetRefHandle));
	// In this case we expect the child to have restarted replication
	UE_NET_ASSERT_FALSE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
}

// Test filtering of object blocked by both asyncloading and filtered out creation dependency
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, CreationDependencyLink_ChildBlockedByAsyncLoadingAndParnetCanBeFiltered)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;

	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::VeryVerbose);
	FReplicationSystemTestClient* Client = CreateClient();

	// Create parent and child with creation link
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerChild = Server->CreateObject(0, 0);
	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	// Force parent & child to stall on async loading
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerChild->NetRefHandle);
	UE::Net::Private::FAsyncLoadingSimulator::AddStalledObject(Client->ReplicationBridge, ServerParent->NetRefHandle);

	// Replicate to client
	Server->UpdateAndSend({Client});

	// Verify that objects are not created and are queued on client
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle) == nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) == nullptr);
	UE_NET_ASSERT_EQ(2, GetClientPendingBatchCount(Client));

	// Filter out child
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerChild->NetRefHandle);

	Server->UpdateAndSend({Client});

	// Should still be in queue due to async loading dep.
	UE_NET_ASSERT_EQ(2, GetClientPendingBatchCount(Client));

	// Remove the loading stall on Child
	UE::Net::Private::FAsyncLoadingSimulator::RemoveStalledObject(Client->ReplicationBridge, ServerChild->NetRefHandle);

	// Need to pump client to process queued batches
	Client->NetUpdate();
	Client->PostSendUpdate();

	// Client child should have been discarded now due to processing endreplication.
	UE_NET_ASSERT_EQ(1, GetClientPendingBatchCount(Client));

	// Filter the child back in
	ReplicationSystem->RemoveFromGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerChild->NetRefHandle);

	Server->UpdateAndSend({Client});

	// Expect it to be queued due to still waiting on parent creation dependency
	UE_NET_ASSERT_EQ(2, GetClientPendingBatchCount(Client));

	// Remove the loading stall on Parent
	UE::Net::Private::FAsyncLoadingSimulator::RemoveStalledObject(Client->ReplicationBridge, ServerParent->NetRefHandle);

	// Need to pump client to process queued batches
	Client->NetUpdate();
	Client->PostSendUpdate();

	// Objects should now exist.
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle) != nullptr);
	UE_NET_ASSERT_TRUE(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle) != nullptr);
	UE_NET_ASSERT_EQ(0, GetClientPendingBatchCount(Client));
}

#endif

} // namespace UE::Net::Private
