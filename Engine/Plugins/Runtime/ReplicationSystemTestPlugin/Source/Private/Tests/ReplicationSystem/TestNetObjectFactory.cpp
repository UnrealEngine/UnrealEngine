// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "ReplicationSystemServerClientTestFixture.h"
#include "ReplicatedTestObjectFactory.h"
#include "Tests/ReplicationSystem/RPC/RPCTestFixture.h"

#include "HAL/IConsoleManager.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/IrisConfig.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/NetObjectFactoryRegistry.h"

//#include "UObject/CoreNetTypes.h"

namespace UE::Net::Private
{

class FNetObjectFactoryTestFixture : public FNetworkAutomationTestSuiteFixture
{
public:

	virtual void SetUp() override
	{
		Super::SetUp();
	}
	virtual void TearDown() override
	{
		Super::TearDown();
	}

private:
	typedef FNetworkAutomationTestSuiteFixture Super;
};

UE_NET_TEST_FIXTURE(FNetObjectFactoryTestFixture, NetFactoryRegistration)
{
	const FName FactoryA = TEXT("NetFactoryA");
	const FName FactoryB = TEXT("NetFactoryB");
	const FName FactoryC = TEXT("NetFactoryC");

	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), FactoryA);
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), FactoryB);
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), FactoryC);

	const FNetObjectFactoryId Id_A = FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryA);
	const FNetObjectFactoryId Id_B = FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryB);
	const FNetObjectFactoryId Id_C = FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryC);

	// Valid the initial factories
	{
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_A));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_B));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_C));
	}

	// Unregister a factory
	{
		FNetObjectFactoryRegistry::UnregisterFactory(FactoryB);

		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryB) == InvalidNetObjectFactoryId);

		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_A));
		UE_NET_ASSERT_FALSE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_B));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_C));

		UE_NET_ASSERT_TRUE(Id_A == FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryA));
		UE_NET_ASSERT_TRUE(Id_C == FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryC));
	}

	// Register yet another factory
	const FName FactoryD = TEXT("NetFactoryD");
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), FactoryD);
	const FNetObjectFactoryId Id_D = FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryD);

	// Validate the new factory
	{
		UE_NET_ASSERT_TRUE(Id_D != InvalidNetObjectFactoryId);
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_D));
	}

	// Validate the old factories
	{
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_A));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_C));

		UE_NET_ASSERT_TRUE(Id_A == FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryA));
		UE_NET_ASSERT_TRUE(Id_C == FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryC));
	}

	// These aren't API validatations but simply show that you need to clear your cached ID when unregistering a factory.
	{
		UE_NET_ASSERT_TRUE(Id_B == Id_D);
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_B));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryB) == InvalidNetObjectFactoryId);
	}

	// Create a replication system to test the factory spawning path
	TUniquePtr<FReplicationSystemTestServer> Server(new FReplicationSystemTestServer(GetName()));

	// Destroy the server
	Server.Reset();

	// Unregister all the factories registered in this unit test
	FNetObjectFactoryRegistry::UnregisterFactory(FactoryA);
	//B is already unregistered FNetObjectFactoryRegistry::UnregisterFactory(FactoryB);
	FNetObjectFactoryRegistry::UnregisterFactory(FactoryC);
	FNetObjectFactoryRegistry::UnregisterFactory(FactoryD);
}

//------------------------------------------------------------------------
// UNetObjectFactory::PostInitSubObjects
//------------------------------------------------------------------------

// Number of subobjects created by the tests that exercise multiple subobjects at once.
static constexpr int32 PostInitSubObjectCount = 3;

// Base for the value written to UTestReplicatedIrisObject::IntA. Each subobject gets Base + its index so that
// tests can tell the subobjects apart, and tell replicated state from default state.
static constexpr int32 SubObjectIntABase = 0x0EAD;

// The root object's factory is told about a single new subobject, after that subobject's state and RepNotifies were applied.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PostInitSubObjects_SingleSubObject)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObjectFactory* ClientFactory = Client->GetReplicationBridge()->GetTestObjectFactory();
	ClientFactory->SetRecordPostInitSubObjectsCalls(true);

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);

	UTestReplicatedIrisSelfDestructingObject* ServerSubObject = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
	ServerSubObject->IntA = SubObjectIntABase;
	ServerSubObject->IntDWithOnRep = SubObjectIntABase;

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 1);

	const UReplicatedTestObjectFactory::FPostInitSubObjectsCall& Call = ClientFactory->PostInitSubObjectsCalls[0];
	UE_NET_ASSERT_EQ(Call.RootObjectHandle, ServerRoot->NetRefHandle);
	UE_NET_ASSERT_EQ(Call.RootObjectInstance.Get(), Client->GetReplicationBridge()->GetReplicatedObject(ServerRoot->NetRefHandle));

	UE_NET_ASSERT_EQ(Call.SubObjectHandles.Num(), 1);
	UE_NET_ASSERT_EQ(Call.SubObjectHandles[0], ServerSubObject->NetRefHandle);
	UE_NET_ASSERT_EQ(Call.SubObjectInstances[0].Get(), Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle));

	UTestReplicatedIrisSelfDestructingObject* ClientSubObject = Cast<UTestReplicatedIrisSelfDestructingObject>(Call.SubObjectInstances[0].Get());
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	UE_NET_ASSERT_EQ(ClientSubObject->NumTimesNetInitializedAsSubObject, 1);

	// The subobject is net-initialized by the time the callback fires: replicated state applied and RepNotifies executed.
	UE_NET_ASSERT_EQ(ClientSubObject->IntAWhenNetInitialized, SubObjectIntABase);
	UE_NET_ASSERT_TRUE(ClientSubObject->bHitOnRepWhenNetInitialized);
}

// A root object that already has subobjects when it starts replicating reports all of them in a single callback.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PostInitSubObjects_MultipleSubObjectsOnInitialReplication)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObjectFactory* ClientFactory = Client->GetReplicationBridge()->GetTestObjectFactory();
	ClientFactory->SetRecordPostInitSubObjectsCalls(true);

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);

	TArray<UTestReplicatedIrisSelfDestructingObject*> ServerSubObjects;
	for (int32 It = 0; It < PostInitSubObjectCount; ++It)
	{
		UTestReplicatedIrisSelfDestructingObject* ServerSubObject = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
		ServerSubObject->IntA = SubObjectIntABase + It;
		ServerSubObject->IntDWithOnRep = SubObjectIntABase + It;
		ServerSubObjects.Add(ServerSubObject);
	}

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerRoot->NetRefHandle));

	Server->UpdateAndSend({Client});

	// The root object and all of its subobjects were created by this update.
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerRoot->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 1);

	const UReplicatedTestObjectFactory::FPostInitSubObjectsCall& Call = ClientFactory->PostInitSubObjectsCalls[0];
	UE_NET_ASSERT_EQ(Call.RootObjectHandle, ServerRoot->NetRefHandle);
	UE_NET_ASSERT_EQ(Call.SubObjectHandles.Num(), PostInitSubObjectCount);

	// The root object itself is net-initialized in the same batch but is never reported as one of its own subobjects.
	UE_NET_ASSERT_FALSE(Call.SubObjectHandles.Contains(ServerRoot->NetRefHandle));

	for (int32 It = 0; It < PostInitSubObjectCount; ++It)
	{
		const int32 ReportedIndex = Call.SubObjectHandles.IndexOfByKey(ServerSubObjects[It]->NetRefHandle);
		UE_NET_ASSERT_NE(ReportedIndex, int32(INDEX_NONE));

		UTestReplicatedIrisSelfDestructingObject* ClientSubObject = Cast<UTestReplicatedIrisSelfDestructingObject>(Call.SubObjectInstances[ReportedIndex].Get());
		UE_NET_ASSERT_NE(ClientSubObject, nullptr);
		UE_NET_ASSERT_EQ(Call.SubObjectInstances[ReportedIndex].Get(), Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObjects[It]->NetRefHandle));
		UE_NET_ASSERT_EQ(ClientSubObject->NumTimesNetInitializedAsSubObject, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->IntAWhenNetInitialized, SubObjectIntABase + It);
		UE_NET_ASSERT_TRUE(ClientSubObject->bHitOnRepWhenNetInitialized);
	}
}

// Subobjects added to an already replicating root object are reported in a single callback of their own, and the
// root object is not reported again for subobjects that were already net-initialized.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PostInitSubObjects_MultipleSubObjectsAfterRootIsReplicated)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObjectFactory* ClientFactory = Client->GetReplicationBridge()->GetTestObjectFactory();
	ClientFactory->SetRecordPostInitSubObjectsCalls(true);

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 0);

	UObject* ClientRoot = Client->GetReplicationBridge()->GetReplicatedObject(ServerRoot->NetRefHandle);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);

	TArray<UTestReplicatedIrisSelfDestructingObject*> ServerSubObjects;
	for (int32 It = 0; It < PostInitSubObjectCount; ++It)
	{
		UTestReplicatedIrisSelfDestructingObject* ServerSubObject = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
		ServerSubObject->IntA = SubObjectIntABase + It;
		ServerSubObject->IntDWithOnRep = SubObjectIntABase + It;
		ServerSubObjects.Add(ServerSubObject);
	}

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 1);

	const UReplicatedTestObjectFactory::FPostInitSubObjectsCall& Call = ClientFactory->PostInitSubObjectsCalls[0];
	UE_NET_ASSERT_EQ(Call.RootObjectHandle, ServerRoot->NetRefHandle);
	UE_NET_ASSERT_EQ(Call.RootObjectInstance.Get(), ClientRoot);
	UE_NET_ASSERT_EQ(Call.SubObjectHandles.Num(), PostInitSubObjectCount);

	for (int32 It = 0; It < PostInitSubObjectCount; ++It)
	{
		const int32 ReportedIndex = Call.SubObjectHandles.IndexOfByKey(ServerSubObjects[It]->NetRefHandle);
		UE_NET_ASSERT_NE(ReportedIndex, int32(INDEX_NONE));

		UTestReplicatedIrisSelfDestructingObject* ClientSubObject = Cast<UTestReplicatedIrisSelfDestructingObject>(Call.SubObjectInstances[ReportedIndex].Get());
		UE_NET_ASSERT_NE(ClientSubObject, nullptr);
		UE_NET_ASSERT_EQ(ClientSubObject->NumTimesNetInitializedAsSubObject, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->IntAWhenNetInitialized, SubObjectIntABase + It);
		UE_NET_ASSERT_TRUE(ClientSubObject->bHitOnRepWhenNetInitialized);
	}
}

#if UE_NET_ASYNCLOADING_DEBUG

// Subobjects whose batch is stalled on async loading are not reported until the batch is unblocked, at which point
// they are all reported in a single callback.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PostInitSubObjects_SubObjectsBlockedByAsyncLoading)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceObjectsToStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);

	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObjectFactory* ClientFactory = Client->GetReplicationBridge()->GetTestObjectFactory();
	ClientFactory->SetRecordPostInitSubObjectsCalls(true);

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);

	Server->UpdateAndSend({Client});

	UObject* ClientRoot = Client->GetReplicationBridge()->GetReplicatedObject(ServerRoot->NetRefHandle);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);

	// Stall the root object's batch, which is the batch the new subobjects will be replicated in.
	FAsyncLoadingSimulator::AddStalledObject(Client->GetReplicationBridge(), ServerRoot->NetRefHandle);

	TArray<UTestReplicatedIrisSelfDestructingObject*> ServerSubObjects;
	for (int32 It = 0; It < PostInitSubObjectCount; ++It)
	{
		UTestReplicatedIrisSelfDestructingObject* ServerSubObject = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
		ServerSubObject->IntA = SubObjectIntABase + It;
		ServerSubObject->IntDWithOnRep = SubObjectIntABase + It;
		ServerSubObjects.Add(ServerSubObject);
	}

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 0);

	for (UTestReplicatedIrisSelfDestructingObject* ServerSubObject : ServerSubObjects)
	{
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerSubObject->NetRefHandle));
	}

	FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->GetReplicationBridge());

	// Pump the client so it processes the queued batch.
	Client->NetUpdate();
	Client->PostSendUpdate();

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 1);

	const UReplicatedTestObjectFactory::FPostInitSubObjectsCall& Call = ClientFactory->PostInitSubObjectsCalls[0];
	UE_NET_ASSERT_EQ(Call.RootObjectHandle, ServerRoot->NetRefHandle);
	UE_NET_ASSERT_EQ(Call.RootObjectInstance.Get(), ClientRoot);
	UE_NET_ASSERT_EQ(Call.SubObjectHandles.Num(), PostInitSubObjectCount);

	for (int32 It = 0; It < PostInitSubObjectCount; ++It)
	{
		const int32 ReportedIndex = Call.SubObjectHandles.IndexOfByKey(ServerSubObjects[It]->NetRefHandle);
		UE_NET_ASSERT_NE(ReportedIndex, int32(INDEX_NONE));

		UTestReplicatedIrisSelfDestructingObject* ClientSubObject = Cast<UTestReplicatedIrisSelfDestructingObject>(Call.SubObjectInstances[ReportedIndex].Get());
		UE_NET_ASSERT_NE(ClientSubObject, nullptr);
		UE_NET_ASSERT_EQ(ClientSubObject->NumTimesNetInitializedAsSubObject, 1);
		UE_NET_ASSERT_EQ(ClientSubObject->IntAWhenNetInitialized, SubObjectIntABase + It);
		UE_NET_ASSERT_TRUE(ClientSubObject->bHitOnRepWhenNetInitialized);
	}
}

// A root object with one already net-initialized subobject gets two more while its batch is stalled on async
// loading, one per stalled frame. Unblocking flushes one queued chunk at a time, so each blocked subobject is
// reported by its own callback and never twice.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PostInitSubObjects_SomeSubObjectsBlockedByAsyncLoading)
{
	TGuardConsoleVariable<bool> ForceEnableAsyncLoadingScope(TEXT("net.Iris.AsyncLoading.ForceEnable"), true);
	TGuardConsoleVariable<bool> ForceObjectsToStallScope(TEXT("net.Iris.AsyncLoading.ForceObjectsToStall"), true);
	 
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObjectFactory* ClientFactory = Client->GetReplicationBridge()->GetTestObjectFactory();
	ClientFactory->SetRecordPostInitSubObjectsCalls(true);

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);

	UTestReplicatedIrisSelfDestructingObject* ServerUnblockedSubObject = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
	ServerUnblockedSubObject->IntA = SubObjectIntABase;
	ServerUnblockedSubObject->IntDWithOnRep = SubObjectIntABase;

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 1);
	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls[0].SubObjectHandles.Num(), 1);
	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls[0].SubObjectHandles[0], ServerUnblockedSubObject->NetRefHandle);

	FAsyncLoadingSimulator::AddStalledObject(Client->GetReplicationBridge(), ServerRoot->NetRefHandle);

	// One subobject per stalled frame, so the client queues two separate chunks for the root object's batch.
	UTestReplicatedIrisSelfDestructingObject* ServerBlockedSubObjectA = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
	ServerBlockedSubObjectA->IntA = SubObjectIntABase + 1;
	ServerBlockedSubObjectA->IntDWithOnRep = SubObjectIntABase + 1;
	Server->UpdateAndSend({Client});

	UTestReplicatedIrisSelfDestructingObject* ServerBlockedSubObjectB = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
	ServerBlockedSubObjectB->IntA = SubObjectIntABase + 2;
	ServerBlockedSubObjectB->IntDWithOnRep = SubObjectIntABase + 2;
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 1);
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerBlockedSubObjectA->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerBlockedSubObjectB->NetRefHandle));

	FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->GetReplicationBridge());

	Client->NetUpdate();
	Client->PostSendUpdate();

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 3);

	// Each blocked subobject is reported exactly once, by the callback for the chunk it arrived in.
	const UReplicatedTestObjectFactory::FPostInitSubObjectsCall& CallA = ClientFactory->PostInitSubObjectsCalls[1];
	UE_NET_ASSERT_EQ(CallA.RootObjectHandle, ServerRoot->NetRefHandle);
	UE_NET_ASSERT_EQ(CallA.SubObjectHandles.Num(), 1);
	UE_NET_ASSERT_EQ(CallA.SubObjectHandles[0], ServerBlockedSubObjectA->NetRefHandle);

	UTestReplicatedIrisSelfDestructingObject* ClientBlockedSubObjectA = Cast<UTestReplicatedIrisSelfDestructingObject>(CallA.SubObjectInstances[0].Get());
	UE_NET_ASSERT_NE(ClientBlockedSubObjectA, nullptr);
	UE_NET_ASSERT_EQ(ClientBlockedSubObjectA->NumTimesNetInitializedAsSubObject, 1);
	UE_NET_ASSERT_EQ(ClientBlockedSubObjectA->IntAWhenNetInitialized, SubObjectIntABase + 1);
	UE_NET_ASSERT_TRUE(ClientBlockedSubObjectA->bHitOnRepWhenNetInitialized);

	const UReplicatedTestObjectFactory::FPostInitSubObjectsCall& CallB = ClientFactory->PostInitSubObjectsCalls[2];
	UE_NET_ASSERT_EQ(CallB.RootObjectHandle, ServerRoot->NetRefHandle);
	UE_NET_ASSERT_EQ(CallB.SubObjectHandles.Num(), 1);
	UE_NET_ASSERT_EQ(CallB.SubObjectHandles[0], ServerBlockedSubObjectB->NetRefHandle);

	UTestReplicatedIrisSelfDestructingObject* ClientBlockedSubObjectB = Cast<UTestReplicatedIrisSelfDestructingObject>(CallB.SubObjectInstances[0].Get());
	UE_NET_ASSERT_NE(ClientBlockedSubObjectB, nullptr);
	UE_NET_ASSERT_EQ(ClientBlockedSubObjectB->NumTimesNetInitializedAsSubObject, 1);
	UE_NET_ASSERT_EQ(ClientBlockedSubObjectB->IntAWhenNetInitialized, SubObjectIntABase + 2);
	UE_NET_ASSERT_TRUE(ClientBlockedSubObjectB->bHitOnRepWhenNetInitialized);
}

#endif // UE_NET_ASYNCLOADING_DEBUG

//------------------------------------------------------------------------
// Subobjects that end their own replication while their own data bunch is still being processed.
// Everything a subobject can react to in its own bunch - PostNetReceive, RepNotifies and RPCs - runs before PostInitSubObjects,
// but a client side StopReplication called from inside the receive path is queued by UReplicationBridge and only applied in
// PostReceiveUpdate. So the subobject is still attached when the root object's factory is told about it, and is gone right after.
//------------------------------------------------------------------------

// A subobject that ends replication of its own handle from PostNetReceive, the way scene graph does when an entity leaves the client's simulation.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, PostInitSubObjects_SubObjectEndsOwnReplicationInPostNetReceive)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObjectFactory* ClientFactory = Client->GetReplicationBridge()->GetTestObjectFactory();
	ClientFactory->SetRecordPostInitSubObjectsCalls(true);

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);

	UTestReplicatedIrisSelfDestructingObject* ServerSubObject = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
	ServerSubObject->IntA = SubObjectIntABase;
	ServerSubObject->bSelfDestructInPostNetReceive = true;

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 1);

	const UReplicatedTestObjectFactory::FPostInitSubObjectsCall& Call = ClientFactory->PostInitSubObjectsCalls[0];
	UE_NET_ASSERT_EQ(Call.SubObjectHandles.Num(), 1);
	UE_NET_ASSERT_EQ(Call.SubObjectHandles[0], ServerSubObject->NetRefHandle);

	// The stop was queued, so the factory still gets a live instance for the subobject that asked to be removed.
	UTestReplicatedIrisSelfDestructingObject* ClientSubObject = Cast<UTestReplicatedIrisSelfDestructingObject>(Call.SubObjectInstances[0].Get());
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	UE_NET_ASSERT_TRUE(ClientSubObject->bSelfDestructed);
	UE_NET_ASSERT_EQ(ClientSubObject->NumTimesNetInitializedAsSubObject, 1);

	// The queued stop is applied when the receive update ends. A client side stop only detaches the instance from replication,
	// destroying it is left to whoever asked for the stop.
	const FNetRefHandleManager& NetRefHandleManager = Client->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager();
	const FInternalNetRefIndex ClientSubObjectIndex = NetRefHandleManager.GetInternalIndex(ServerSubObject->NetRefHandle);
	UE_NET_ASSERT_NE(ClientSubObjectIndex, FInternalNetRefIndex(InvalidInternalNetRefIndex));
	UE_NET_ASSERT_EQ(NetRefHandleManager.GetReplicatedObjectInstance(ClientSubObjectIndex), nullptr);
	UE_NET_ASSERT_TRUE(IsValid(ClientSubObject));
}

// A client RPC sent in the same bunch as the subobject's creation runs before PostInitSubObjects, so it can end the subobject's replication first.
UE_NET_TEST_FIXTURE(FRPCTestFixture, PostInitSubObjects_SubObjectEndsOwnReplicationInRPCFromSameBunch)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObjectFactory* ClientFactory = Client->GetReplicationBridge()->GetTestObjectFactory();
	ClientFactory->SetRecordPostInitSubObjectsCalls(true);

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);
	Server->ReplicationSystem->SetOwningNetConnection(ServerRoot->NetRefHandle, Client->ConnectionIdOnServer);

	UTestReplicatedIrisSelfDestructingObject* ServerSubObject = Server->CreateSubObject<UTestReplicatedIrisSelfDestructingObject>(ServerRoot->NetRefHandle);
	ServerSubObject->IntA = SubObjectIntABase;
	ServerSubObject->bIsServerObject = true;
	ServerSubObject->ReplicationSystem = Server->GetReplicationSystem();
	ServerSubObject->RootObject = ServerRoot;

	// Queued before the subobject has ever replicated, so the RPC rides along with the subobject's creation and initial state.
	ServerSubObject->ClientRPC_SelfDestruct();

	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(ClientFactory->PostInitSubObjectsCalls.Num(), 1);

	const UReplicatedTestObjectFactory::FPostInitSubObjectsCall& Call = ClientFactory->PostInitSubObjectsCalls[0];
	UE_NET_ASSERT_EQ(Call.SubObjectHandles.Num(), 1);
	UE_NET_ASSERT_EQ(Call.SubObjectHandles[0], ServerSubObject->NetRefHandle);

	// The stop was queued, so the factory still gets a live instance for the subobject that asked to be removed.
	UTestReplicatedIrisSelfDestructingObject* ClientSubObject = Cast<UTestReplicatedIrisSelfDestructingObject>(Call.SubObjectInstances[0].Get());
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	UE_NET_ASSERT_TRUE(ClientSubObject->bSelfDestructed);
	UE_NET_ASSERT_EQ(ClientSubObject->NumTimesNetInitializedAsSubObject, 1);

	// The queued stop is applied when the receive update ends. A client side stop only detaches the instance from replication,
	// destroying it is left to whoever asked for the stop.
	const FNetRefHandleManager& NetRefHandleManager = Client->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager();
	const FInternalNetRefIndex ClientSubObjectIndex = NetRefHandleManager.GetInternalIndex(ServerSubObject->NetRefHandle);
	UE_NET_ASSERT_NE(ClientSubObjectIndex, FInternalNetRefIndex(InvalidInternalNetRefIndex));
	UE_NET_ASSERT_EQ(NetRefHandleManager.GetReplicatedObjectInstance(ClientSubObjectIndex), nullptr);
	UE_NET_ASSERT_TRUE(IsValid(ClientSubObject));
}

UE_NET_TEST_FIXTURE(FNetObjectFactoryTestFixture, NetFactoryIdsAreDeterministicWhenLocked)
{
	// Register NameSorted factories in reverse lexical order, and a Pinned factory last, to prove
	// the locked table does not depend on registration order.
	const FName SortedLateName = TEXT("NetFactoryTest_Zulu");
	const FName SortedEarlyName = TEXT("NetFactoryTest_Alpha");
	const FName PinnedName = TEXT("NetFactoryTest_Pinned");

	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), SortedLateName);
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), SortedEarlyName);
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), PinnedName, ENetObjectFactoryOrder::Pinned);

	// Locking canonicalizes the table: holes compacted, pinned entries first in registration
	// order, everything else in lexical name order, ids matching indices.
	FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(false);

	// Validate the canonical invariants over the whole table
	{
		const TConstArrayView<FNetObjectFactoryRegistry::FFactoryData> Factories = FNetObjectFactoryRegistry::GetRegisteredFactories();

		bool bSeenNameSorted = false;
		FName PreviousSortedName;
		for (int32 Index = 0; Index < Factories.Num(); ++Index)
		{
			const FNetObjectFactoryRegistry::FFactoryData& Data = Factories[Index];

			UE_NET_ASSERT_FALSE(Data.Name.IsNone());
			UE_NET_ASSERT_TRUE(Data.Id == static_cast<FNetObjectFactoryId>(Index));

			if (Data.Order == ENetObjectFactoryOrder::Pinned)
			{
				// Pinned entries form the table prefix
				UE_NET_ASSERT_FALSE(bSeenNameSorted);
			}
			else
			{
				if (bSeenNameSorted)
				{
					UE_NET_ASSERT_TRUE(PreviousSortedName.Compare(Data.Name) < 0);
				}
				bSeenNameSorted = true;
				PreviousSortedName = Data.Name;
			}
		}
	}

	// Validate the relative order of this test's factories
	{
		const FNetObjectFactoryId PinnedId = FNetObjectFactoryRegistry::GetFactoryIdFromName(PinnedName);
		const FNetObjectFactoryId SortedEarlyId = FNetObjectFactoryRegistry::GetFactoryIdFromName(SortedEarlyName);
		const FNetObjectFactoryId SortedLateId = FNetObjectFactoryRegistry::GetFactoryIdFromName(SortedLateName);

		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(PinnedId));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(SortedEarlyId));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(SortedLateId));

		UE_NET_ASSERT_TRUE(PinnedId < SortedEarlyId);
		UE_NET_ASSERT_TRUE(SortedEarlyId < SortedLateId);

		// A name that is not registered must also miss through the locked-table lookup path
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::GetFactoryIdFromName(TEXT("NetFactoryTest_DoesNotExist")) == InvalidNetObjectFactoryId);
	}

	// Reopen registration and clean up the factories registered by this unit test
	FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(true);
	FNetObjectFactoryRegistry::UnregisterFactory(SortedLateName);
	FNetObjectFactoryRegistry::UnregisterFactory(SortedEarlyName);
	FNetObjectFactoryRegistry::UnregisterFactory(PinnedName);

	// The lock above reassigned every id, and unregistering leaves holes ahead of the surviving
	// factories. Round-trip the lock so the table is canonicalized again and later fixtures build
	// bridges against the same table they started the suite with.
	FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(false);
	FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(true);
}

} // end namespace UE::Net::Private