// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "ReplicatedTestObjectWithCallbackOrder.h"
#include "Tests/ReplicationSystem/RPC/RPCTestFixture.h"

#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"

namespace UE::Net::Private
{

//------------------------------------------------------------------------
// Ordering of the client receive-path callbacks - NetInit, PostNetReceive, RepNotifies, RPCs and PostInitSubObjects -
// on the legacy path and with the EReplicationBridgeCreateNetRefHandleResultFlags::AlwaysNetInitSubObjectsBeforeRoot trait.
//
// Legacy path, per root object batch:
//     OnReps for every object, then (NetInit, RPCs) per object starting with the root object, then PostInitSubObjects.
//
// With the trait:
//     NetInit per subobject, then PostInitSubObjects, then the root object's NetInit, then OnReps for every object, then RPCs.
//     So a root object is net-initialized only once every subobject it arrived with is, and nothing the batch replicated
//     has run a user callback yet.
//
// A test picks the path by setting bAlwaysNetInitSubObjectsBeforeRoot on the server instance before its first replication. The value
// travels in the creation header and the client factory turns it into the creation flag.
//------------------------------------------------------------------------

class FNetInitBeforeOnRepsTestFixture : public FRPCTestFixture
{
	typedef FRPCTestFixture Super;

protected:

	// Values written to the replicated members. Distinct per object so tests can tell replicated state from default state.
	static constexpr int32 RootIntABase = 0x0D00;
	static constexpr int32 RootIntDBase = 0x0E00;
	static constexpr int32 SubObjectIntABase = 0x0F00;
	static constexpr int32 SubObjectIntDBase = 0x1000;

	// Number of subobjects created by the tests that exercise more than one.
	static constexpr int32 SubObjectCount = 2;

	/** Creates a root object owned by Client, so it can receive client RPCs. */
	UTestReplicatedObjectWithCallbackOrder* CreateServerRootObject(FReplicationSystemTestClient* Client, bool bAlwaysNetInitSubObjectsBeforeRoot, int32 Index = 0)
	{
		UTestReplicatedObjectWithCallbackOrder* ServerRoot = Server->CreateObject<UTestReplicatedObjectWithCallbackOrder>();
		ServerRoot->bAlwaysNetInitSubObjectsBeforeRoot = bAlwaysNetInitSubObjectsBeforeRoot;
		ServerRoot->IntA = RootIntABase + Index;
		ServerRoot->IntDWithOnRep = RootIntDBase + Index;
		ServerRoot->InitAsServerObject(Server->GetReplicationSystem());
		Server->ReplicationSystem->SetOwningNetConnection(ServerRoot->NetRefHandle, Client->ConnectionIdOnServer);

		return ServerRoot;
	}

	UTestReplicatedObjectWithCallbackOrder* CreateServerSubObject(UTestReplicatedObjectWithCallbackOrder* ServerRoot, bool bAlwaysNetInitSubObjectsBeforeRoot, int32 Index)
	{
		UTestReplicatedObjectWithCallbackOrder* ServerSubObject = Server->CreateSubObject<UTestReplicatedObjectWithCallbackOrder>(ServerRoot->NetRefHandle);
		ServerSubObject->bAlwaysNetInitSubObjectsBeforeRoot = bAlwaysNetInitSubObjectsBeforeRoot;
		ServerSubObject->IntA = SubObjectIntABase + Index;
		ServerSubObject->IntDWithOnRep = SubObjectIntDBase + Index;
		ServerSubObject->InitAsServerObject(Server->GetReplicationSystem(), ServerRoot);

		return ServerSubObject;
	}

	UTestReplicatedObjectWithCallbackOrder* GetClientObject(FReplicationSystemTestClient* Client, UTestReplicatedObjectWithCallbackOrder* ServerObject)
	{
		return Cast<UTestReplicatedObjectWithCallbackOrder>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	}

	/** Reads the trait as it was cached on the client's FReplicatedObjectData, which is what the receive path branches on. */
	bool ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(FReplicationSystemTestClient* Client, FNetRefHandle Handle)
	{
		const FNetRefHandleManager& NetRefHandleManager = Client->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager();
		const FInternalNetRefIndex InternalIndex = NetRefHandleManager.GetInternalIndex(Handle);

		return InternalIndex != InvalidInternalNetRefIndex && NetRefHandleManager.GetReplicatedObjectDataNoCheck(InternalIndex).bAlwaysNetInitSubObjectsBeforeRoot != 0U;
	}
};

//------------------------------------------------------------------------
// Legacy path
//------------------------------------------------------------------------

// Without the trait a root object sees its state applied, then PostNetReceive, then its RepNotifies, then NetInit, then its RPCs.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, LegacyPath_RootObjectCallbackOrder)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, false);

	// Queued before the object has ever replicated so the RPC rides along with the creation and initial state.
	ServerRoot->ClientRPC_Record();

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_FALSE(ClientRoot->bAlwaysNetInitSubObjectsBeforeRoot);
	UE_NET_ASSERT_FALSE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerRoot->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientRoot->NetInitCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->PostNetReceiveCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ClientRPCCount, 1);

	UE_NET_ASSERT_LT(ClientRoot->PostNetReceiveOrder, ClientRoot->RepNotifyOrder);
	UE_NET_ASSERT_LT(ClientRoot->RepNotifyOrder, ClientRoot->NetInitOrder);
	UE_NET_ASSERT_LT(ClientRoot->NetInitOrder, ClientRoot->ClientRPCOrder);

	// Both OnReps had already run by the time the object was net-initialized, the RPC had not.
	UE_NET_ASSERT_TRUE(ClientRoot->bPostNetReceiveCalledWhenNetInit);
	UE_NET_ASSERT_TRUE(ClientRoot->bRepNotifyCalledWhenNetInit);
	UE_NET_ASSERT_FALSE(ClientRoot->bClientRPCCalledWhenNetInit);

	UE_NET_ASSERT_EQ(ClientRoot->IntAWhenNetInit, RootIntABase);
	UE_NET_ASSERT_EQ(ClientRoot->IntDWhenNetInit, RootIntDBase);
}

// Without the trait every object in the batch runs its OnReps before any object is net-initialized, and each object's
// RPCs run right after its own NetInit. PostInitSubObjects closes the batch.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, LegacyPath_SubObjectCallbackOrder)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, false);
	ServerRoot->ClientRPC_Record();

	TArray<UTestReplicatedObjectWithCallbackOrder*> ServerSubObjects;
	for (int32 It = 0; It < SubObjectCount; ++It)
	{
		UTestReplicatedObjectWithCallbackOrder* ServerSubObject = CreateServerSubObject(ServerRoot, false, It);
		ServerSubObject->ClientRPC_Record();
		ServerSubObjects.Add(ServerSubObject);
	}

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);

	for (int32 It = 0; It < SubObjectCount; ++It)
	{
		UTestReplicatedObjectWithCallbackOrder* ClientSubObject = GetClientObject(Client, ServerSubObjects[It]);
		UE_NET_ASSERT_NE(ClientSubObject, nullptr);

		UE_NET_ASSERT_EQ(ClientSubObject->NetInitCount, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->PostNetReceiveCount, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->RepNotifyCount, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->ClientRPCCount, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->PostInitSubObjectsCount, 1);

		UE_NET_ASSERT_LT(ClientSubObject->PostNetReceiveOrder, ClientSubObject->RepNotifyOrder);
		UE_NET_ASSERT_LT(ClientSubObject->RepNotifyOrder, ClientSubObject->NetInitOrder);
		UE_NET_ASSERT_LT(ClientSubObject->NetInitOrder, ClientSubObject->ClientRPCOrder);

		UE_NET_ASSERT_TRUE(ClientSubObject->bPostNetReceiveCalledWhenNetInit);
		UE_NET_ASSERT_TRUE(ClientSubObject->bRepNotifyCalledWhenNetInit);
		UE_NET_ASSERT_FALSE(ClientSubObject->bClientRPCCalledWhenNetInit);

		UE_NET_ASSERT_EQ(ClientSubObject->IntAWhenNetInit, SubObjectIntABase + It);
		UE_NET_ASSERT_EQ(ClientSubObject->IntDWhenNetInit, SubObjectIntDBase + It);

		// Every object's OnReps run before the first NetInit of the batch, which is the root object's.
		UE_NET_ASSERT_LT(ClientSubObject->RepNotifyOrder, ClientRoot->NetInitOrder);

		// The root object is net-initialized, and gets its RPCs, before any of its subobjects are.
		UE_NET_ASSERT_LT(ClientRoot->ClientRPCOrder, ClientSubObject->NetInitOrder);

		// The root object's factory is told about the net-initialized subobjects only once the whole batch is dispatched.
		UE_NET_ASSERT_LT(ClientSubObject->ClientRPCOrder, ClientSubObject->PostInitSubObjectsOrder);
	}

	// The root object is never reported as one of its own subobjects.
	UE_NET_ASSERT_EQ(ClientRoot->PostInitSubObjectsCount, 0);
}

//------------------------------------------------------------------------
// AlwaysNetInitSubObjectsBeforeRoot trait
//------------------------------------------------------------------------

// With the trait a root object is net-initialized before its own PostNetReceive and RepNotifies, but its replicated
// state has already been applied - only the callbacks are delayed, not the state.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, Trait_RootObjectCallbackOrder)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	ServerRoot->ClientRPC_Record();

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);

	// The trait travelled in the creation header and reached the client's FReplicatedObjectData.
	UE_NET_ASSERT_TRUE(ClientRoot->bAlwaysNetInitSubObjectsBeforeRoot);
	UE_NET_ASSERT_TRUE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerRoot->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientRoot->NetInitCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->PostNetReceiveCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientRoot->ClientRPCCount, 1);

	UE_NET_ASSERT_LT(ClientRoot->NetInitOrder, ClientRoot->PostNetReceiveOrder);
	UE_NET_ASSERT_LT(ClientRoot->PostNetReceiveOrder, ClientRoot->RepNotifyOrder);
	UE_NET_ASSERT_LT(ClientRoot->RepNotifyOrder, ClientRoot->ClientRPCOrder);

	UE_NET_ASSERT_FALSE(ClientRoot->bPostNetReceiveCalledWhenNetInit);
	UE_NET_ASSERT_FALSE(ClientRoot->bRepNotifyCalledWhenNetInit);
	UE_NET_ASSERT_FALSE(ClientRoot->bClientRPCCalledWhenNetInit);

	// Received state is applied before NetInit on both paths.
	UE_NET_ASSERT_EQ(ClientRoot->IntAWhenNetInit, RootIntABase);
	UE_NET_ASSERT_EQ(ClientRoot->IntDWhenNetInit, RootIntDBase);
}

// A root object with the trait delays the callbacks of its whole batch: its subobjects are net-initialized and reported
// to the factory, then the root object is net-initialized, then the OnReps run and finally the RPCs.
// The subobjects themselves ask for nothing - they inherit the trait from their root object.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, Trait_SubObjectsInheritTraitFromRootObject)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);
	ServerRoot->ClientRPC_Record();

	TArray<UTestReplicatedObjectWithCallbackOrder*> ServerSubObjects;
	for (int32 It = 0; It < SubObjectCount; ++It)
	{
		UTestReplicatedObjectWithCallbackOrder* ServerSubObject = CreateServerSubObject(ServerRoot, false, It);
		ServerSubObject->ClientRPC_Record();
		ServerSubObjects.Add(ServerSubObject);
	}

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_TRUE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerRoot->NetRefHandle));

	UE_NET_ASSERT_LT(ClientRoot->NetInitOrder, ClientRoot->PostNetReceiveOrder);

	for (int32 It = 0; It < SubObjectCount; ++It)
	{
		UTestReplicatedObjectWithCallbackOrder* ClientSubObject = GetClientObject(Client, ServerSubObjects[It]);
		UE_NET_ASSERT_NE(ClientSubObject, nullptr);

		// The subobject asked for nothing of its own, the flag was inherited from the root object.
		UE_NET_ASSERT_FALSE(ClientSubObject->bAlwaysNetInitSubObjectsBeforeRoot);
		UE_NET_ASSERT_TRUE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerSubObjects[It]->NetRefHandle));

		UE_NET_ASSERT_EQ(ClientSubObject->NetInitCount, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->PostNetReceiveCount, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->RepNotifyCount, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->ClientRPCCount, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->PostInitSubObjectsCount, 1);

		UE_NET_ASSERT_LT(ClientSubObject->NetInitOrder, ClientSubObject->PostNetReceiveOrder);
		UE_NET_ASSERT_LT(ClientSubObject->PostNetReceiveOrder, ClientSubObject->RepNotifyOrder);
		UE_NET_ASSERT_LT(ClientSubObject->RepNotifyOrder, ClientSubObject->ClientRPCOrder);

		UE_NET_ASSERT_FALSE(ClientSubObject->bPostNetReceiveCalledWhenNetInit);
		UE_NET_ASSERT_FALSE(ClientSubObject->bRepNotifyCalledWhenNetInit);
		UE_NET_ASSERT_FALSE(ClientSubObject->bClientRPCCalledWhenNetInit);

		UE_NET_ASSERT_EQ(ClientSubObject->IntAWhenNetInit, SubObjectIntABase + It);
		UE_NET_ASSERT_EQ(ClientSubObject->IntDWhenNetInit, SubObjectIntDBase + It);

		// This is what the trait exists for: every subobject is net-initialized, and reported to the factory, before the
		// root object is net-initialized, and no OnRep of the batch has run by then.
		UE_NET_ASSERT_LT(ClientSubObject->NetInitOrder, ClientSubObject->PostInitSubObjectsOrder);
		UE_NET_ASSERT_LT(ClientSubObject->PostInitSubObjectsOrder, ClientRoot->NetInitOrder);
		UE_NET_ASSERT_LT(ClientRoot->NetInitOrder, ClientRoot->PostNetReceiveOrder);
		UE_NET_ASSERT_LT(ClientRoot->NetInitOrder, ClientSubObject->PostNetReceiveOrder);

		// RPCs are dispatched after every object's OnReps, not interleaved with the per-object NetInits.
		UE_NET_ASSERT_LT(ClientRoot->RepNotifyOrder, ClientSubObject->ClientRPCOrder);
		UE_NET_ASSERT_LT(ClientSubObject->RepNotifyOrder, ClientRoot->ClientRPCOrder);
	}

	UE_NET_ASSERT_EQ(ClientRoot->PostInitSubObjectsCount, 0);
}

// The root object owns the decision for the whole batch. A subobject asking for the trait under a root object that does
// not has its request discarded outright - the flag it caches is the root object's, and it gets the legacy ordering.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, Trait_SubObjectTraitIsOverwrittenByRootObject)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, false);
	ServerRoot->ClientRPC_Record();

	TArray<UTestReplicatedObjectWithCallbackOrder*> ServerSubObjects;
	for (int32 It = 0; It < SubObjectCount; ++It)
	{
		UTestReplicatedObjectWithCallbackOrder* ServerSubObject = CreateServerSubObject(ServerRoot, true, It);
		ServerSubObject->ClientRPC_Record();
		ServerSubObjects.Add(ServerSubObject);
	}

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_FALSE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerRoot->NetRefHandle));

	UE_NET_ASSERT_LT(ClientRoot->PostNetReceiveOrder, ClientRoot->NetInitOrder);

	for (int32 It = 0; It < SubObjectCount; ++It)
	{
		UTestReplicatedObjectWithCallbackOrder* ClientSubObject = GetClientObject(Client, ServerSubObjects[It]);
		UE_NET_ASSERT_NE(ClientSubObject, nullptr);

		// The subobject asked for the trait, but the root object's value is what got cached for it.
		UE_NET_ASSERT_TRUE(ClientSubObject->bAlwaysNetInitSubObjectsBeforeRoot);
		UE_NET_ASSERT_FALSE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerSubObjects[It]->NetRefHandle));

		// Legacy ordering all the same, because the root object of the batch did not ask for the trait.
		UE_NET_ASSERT_LT(ClientSubObject->PostNetReceiveOrder, ClientSubObject->RepNotifyOrder);
		UE_NET_ASSERT_LT(ClientSubObject->RepNotifyOrder, ClientSubObject->NetInitOrder);
		UE_NET_ASSERT_LT(ClientSubObject->NetInitOrder, ClientSubObject->ClientRPCOrder);
		UE_NET_ASSERT_LT(ClientSubObject->ClientRPCOrder, ClientSubObject->PostInitSubObjectsOrder);

		UE_NET_ASSERT_TRUE(ClientSubObject->bPostNetReceiveCalledWhenNetInit);
		UE_NET_ASSERT_TRUE(ClientSubObject->bRepNotifyCalledWhenNetInit);
	}
}

// A subobject added to a root object that is already replicating gets the trait ordering in its own batch.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, Trait_SubObjectAddedToAlreadyReplicatingRootObject)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerRoot = CreateServerRootObject(Client, true);

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientRoot = GetClientObject(Client, ServerRoot);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_EQ(ClientRoot->NetInitCount, 1);

	// Only the second batch is of interest.
	ClientRoot->ResetRecordedCallbacks();

	UTestReplicatedObjectWithCallbackOrder* ServerSubObject = CreateServerSubObject(ServerRoot, false, 0);
	ServerSubObject->ClientRPC_Record();

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientSubObject = GetClientObject(Client, ServerSubObject);
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	UE_NET_ASSERT_TRUE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerSubObject->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientSubObject->NetInitCount, 1);
	UE_NET_ASSERT_EQ(ClientSubObject->PostNetReceiveCount, 1);
	UE_NET_ASSERT_EQ(ClientSubObject->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientSubObject->ClientRPCCount, 1);
	UE_NET_ASSERT_EQ(ClientSubObject->PostInitSubObjectsCount, 1);

	UE_NET_ASSERT_LT(ClientSubObject->NetInitOrder, ClientSubObject->PostInitSubObjectsOrder);
	UE_NET_ASSERT_LT(ClientSubObject->PostInitSubObjectsOrder, ClientSubObject->PostNetReceiveOrder);
	UE_NET_ASSERT_LT(ClientSubObject->PostNetReceiveOrder, ClientSubObject->RepNotifyOrder);
	UE_NET_ASSERT_LT(ClientSubObject->RepNotifyOrder, ClientSubObject->ClientRPCOrder);

	UE_NET_ASSERT_FALSE(ClientSubObject->bPostNetReceiveCalledWhenNetInit);
	UE_NET_ASSERT_FALSE(ClientSubObject->bRepNotifyCalledWhenNetInit);
	UE_NET_ASSERT_EQ(ClientSubObject->IntAWhenNetInit, SubObjectIntABase);

	// The root object had no state to send, so it contributed no callbacks to this batch.
	UE_NET_ASSERT_EQ(ClientRoot->NetInitCount, 0);
	UE_NET_ASSERT_EQ(ClientRoot->PostNetReceiveCount, 0);
}

// The trait only reorders the initial-state callbacks. On later updates there is no NetInit to wait for, and reliable
// RPCs still run before the received state is applied, exactly as on the legacy path.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, Trait_SubsequentUpdateKeepsReliableRPCsBeforeState)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerLegacyRoot = CreateServerRootObject(Client, false, 0);
	UTestReplicatedObjectWithCallbackOrder* ServerTraitRoot = CreateServerRootObject(Client, true, 1);

	UTestReplicatedObjectWithCallbackOrder* ServerLegacySubObject = CreateServerSubObject(ServerLegacyRoot, false, 0);
	UTestReplicatedObjectWithCallbackOrder* ServerTraitSubObject = CreateServerSubObject(ServerTraitRoot, false, 1);

	Server->UpdateAndSend({Client});

	TArray<UTestReplicatedObjectWithCallbackOrder*> ServerObjects({ServerLegacyRoot, ServerTraitRoot, ServerLegacySubObject, ServerTraitSubObject});

	for (UTestReplicatedObjectWithCallbackOrder* ServerObject : ServerObjects)
	{
		UTestReplicatedObjectWithCallbackOrder* ClientObject = GetClientObject(Client, ServerObject);
		UE_NET_ASSERT_NE(ClientObject, nullptr);
		UE_NET_ASSERT_EQ(ClientObject->NetInitCount, 1);

		ClientObject->ResetRecordedCallbacks();
	}

	// Dirty the state and queue a reliable client RPC on objects that are already replicating.
	for (UTestReplicatedObjectWithCallbackOrder* ServerObject : ServerObjects)
	{
		ServerObject->IntDWithOnRep += 1;
		ServerObject->ClientRPC_Record();
	}

	Server->UpdateAndSend({Client});

	for (UTestReplicatedObjectWithCallbackOrder* ServerObject : ServerObjects)
	{
		UTestReplicatedObjectWithCallbackOrder* ClientObject = GetClientObject(Client, ServerObject);
		UE_NET_ASSERT_NE(ClientObject, nullptr);

		// No initial state this time, so nothing is net-initialized and no subobject is reported to the factory.
		UE_NET_ASSERT_EQ(ClientObject->NetInitCount, 0);
		UE_NET_ASSERT_EQ(ClientObject->PostInitSubObjectsCount, 0);

		UE_NET_ASSERT_EQ(ClientObject->ClientRPCCount, 1);
		UE_NET_ASSERT_EQ(ClientObject->PostNetReceiveCount, 1);
		UE_NET_ASSERT_EQ(ClientObject->RepNotifyCount, 1);

		UE_NET_ASSERT_LT(ClientObject->ClientRPCOrder, ClientObject->PostNetReceiveOrder);
		UE_NET_ASSERT_LT(ClientObject->PostNetReceiveOrder, ClientObject->RepNotifyOrder);
	}
}

//------------------------------------------------------------------------
// Trait ordering across two root objects
//
// The trait's guarantee - every subobject net-initialized, and PostInitSubObjects run, before any OnRep - is scoped to a
// single root object's batch. Two root objects are flushed as separate batches, so a subobject arriving on one root is
// only net-initialized before the other root's OnReps if that root's batch happens to be flushed first. A creation
// dependency does not supply that ordering: it only orders the pair while the parent is still unsent, and once both are
// created the two carry equal scheduling priorities.
//------------------------------------------------------------------------

// Both roots replicate for the first time in the same frame, so the creation dependency is still in force.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, Trait_CreationDependencyOrdersInitialStateAcrossRootObjects)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerParent = CreateServerRootObject(Client, true, 0);
	UTestReplicatedObjectWithCallbackOrder* ServerChild = CreateServerRootObject(Client, true, 1);

	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	Server->ReplicationSystem->SetStaticPriority(ServerParent->NetRefHandle, 1.0f);
	Server->ReplicationSystem->SetStaticPriority(ServerChild->NetRefHandle, 1.0f);

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientParent = GetClientObject(Client, ServerParent);
	UTestReplicatedObjectWithCallbackOrder* ClientChild = GetClientObject(Client, ServerChild);

	UE_NET_ASSERT_NE(ClientParent, nullptr);
	UE_NET_ASSERT_NE(ClientChild, nullptr);
	UE_NET_ASSERT_TRUE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerParent->NetRefHandle));
	UE_NET_ASSERT_TRUE(ClientObjectDataAlwaysNetInitSubObjectsBeforeRoot(Client, ServerChild->NetRefHandle));

	// The creation dependency puts the parent's batch first while it is still unsent.
	UE_NET_ASSERT_LT(ClientParent->NetInitOrder, ClientChild->NetInitOrder);
}

// The trait is batch-scoped, and stays batch-scoped when several root objects replicate together: each root's subobjects
// are net-initialized before that root's own OnReps, and nothing is promised about one root's callbacks relative to
// another's. Ordering the batches themselves is the scheduler's business, not the trait's.
UE_NET_TEST_FIXTURE(FNetInitBeforeOnRepsTestFixture, Trait_SubObjectNetInitPrecedesOwnRootOnRepWithMultipleRootObjects)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedObjectWithCallbackOrder* ServerParent = CreateServerRootObject(Client, true, 0);
	UTestReplicatedObjectWithCallbackOrder* ServerChild = CreateServerRootObject(Client, true, 1);

	Server->GetReplicationBridge()->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	Server->ReplicationSystem->SetStaticPriority(ServerParent->NetRefHandle, 1.0f);
	Server->ReplicationSystem->SetStaticPriority(ServerChild->NetRefHandle, 1.0f);

	// Get both roots created and confirmed so no creation dependency remains unsent.
	Server->UpdateAndSend({Client});
	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientParent = GetClientObject(Client, ServerParent);
	UTestReplicatedObjectWithCallbackOrder* ClientChild = GetClientObject(Client, ServerChild);

	UE_NET_ASSERT_NE(ClientParent, nullptr);
	UE_NET_ASSERT_NE(ClientChild, nullptr);

	ClientParent->ResetRecordedCallbacks();
	ClientChild->ResetRecordedCallbacks();

	// One packet delivers a new subobject to each root, plus a property change on each root that fires an OnRep.
	UTestReplicatedObjectWithCallbackOrder* ServerParentSubObject = CreateServerSubObject(ServerParent, true, 0);
	UTestReplicatedObjectWithCallbackOrder* ServerChildSubObject = CreateServerSubObject(ServerChild, true, 1);
	ServerParent->IntDWithOnRep = RootIntDBase + 0x10;
	ServerChild->IntDWithOnRep = RootIntDBase + 0x11;

	Server->UpdateAndSend({Client});

	UTestReplicatedObjectWithCallbackOrder* ClientParentSubObject = GetClientObject(Client, ServerParentSubObject);
	UTestReplicatedObjectWithCallbackOrder* ClientChildSubObject = GetClientObject(Client, ServerChildSubObject);

	UE_NET_ASSERT_NE(ClientParentSubObject, nullptr);
	UE_NET_ASSERT_NE(ClientChildSubObject, nullptr);

	UE_NET_ASSERT_EQ(ClientParentSubObject->NetInitCount, 1);
	UE_NET_ASSERT_EQ(ClientChildSubObject->NetInitCount, 1);
	UE_NET_ASSERT_EQ(ClientParent->RepNotifyCount, 1);
	UE_NET_ASSERT_EQ(ClientChild->RepNotifyCount, 1);

	// Each root's own subobject is net-initialized, and PostInitSubObjects run, before that root's OnReps.
	UE_NET_ASSERT_LT(ClientParentSubObject->NetInitOrder, ClientParent->RepNotifyOrder);
	UE_NET_ASSERT_LT(ClientParentSubObject->PostInitSubObjectsOrder, ClientParent->RepNotifyOrder);

	UE_NET_ASSERT_LT(ClientChildSubObject->NetInitOrder, ClientChild->RepNotifyOrder);
	UE_NET_ASSERT_LT(ClientChildSubObject->PostInitSubObjectsOrder, ClientChild->RepNotifyOrder);
}

} // end namespace UE::Net::Private
