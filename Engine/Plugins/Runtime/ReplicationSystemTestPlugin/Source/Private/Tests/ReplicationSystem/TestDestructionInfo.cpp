// Copyright Epic Games, Inc. All Rights Reserved.

#include "ReplicationSystemServerClientTestFixture.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectGroups.h"
#include "Tests/EnsureScope.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Net::Private
{

class FTestDestructionInfoFixture : public FReplicationSystemServerClientTestFixture
{
protected:
	virtual void SetUp() override
	{
		FReplicationSystemServerClientTestFixture::SetUp();

		Container.Reset(NewObject<UPackage>(nullptr, MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName("/Temp/TestDestructionInfoContainer")), RF_Transient));
		ContainerGroup = Server->GetReplicationBridge()->CreateContainerGroup(Container.Get(), FName("TestDestructionInfoContainer"));
	}

	virtual void TearDown() override
	{
		Container.Reset();
		FReplicationSystemServerClientTestFixture::TearDown();
	}

	FNetRefHandle StoreDestructionInfo(FNetRefHandle Handle)
	{
		const FDestructionParameters Params
		{
			.Location = FVector::ZeroVector,
			.Container = Container.Get(),
			.NetFactoryId = Server->GetReplicationBridge()->GetTestObjectFactoryId(),
		};

		return Server->GetReplicationBridge()->StoreDestructionInfo(Handle, Params);
	}

	FInternalNetRefIndex GetServerInternalIndex(FNetRefHandle Handle) const
	{
		return Server->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager().GetInternalIndex(Handle);
	}

	FNetObjectGroups& GetServerGroups() const
	{
		return Server->GetReplicationSystem()->GetReplicationSystemInternal()->GetGroups();
	}

	void TickServer()
	{
		Server->NetUpdate();
		Server->PostSendUpdate();
	}

	TStrongObjectPtr<UPackage> Container;
	FNetObjectGroupHandle ContainerGroup;
};

UE_NET_TEST_FIXTURE(FTestDestructionInfoFixture, RemovedDestructionInfoLeavesContainerGroup)
{
	UTestReplicatedIrisObject* ServerObject = Server->CreateStablyNamedObject<UTestReplicatedIrisObject>(TEXT("StableObject"));
	UE_NET_ASSERT_TRUE(ServerObject->NetRefHandle.IsStatic());

	TickServer();

	const FNetRefHandle DestructionInfoHandle = StoreDestructionInfo(ServerObject->NetRefHandle);
	UE_NET_ASSERT_TRUE(DestructionInfoHandle.IsValid());

	const FInternalNetRefIndex DestructionInfoIndex = GetServerInternalIndex(DestructionInfoHandle);
	UE_NET_ASSERT_NE(DestructionInfoIndex, InvalidInternalNetRefIndex);
	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->IsInGroup(ContainerGroup, DestructionInfoHandle));

	Server->GetReplicationBridge()->EndReplication(ServerObject);
	TickServer();

	// Restarting replication of the static object removes its destruction info.
	Server->GetReplicationBridge()->BeginReplication(ServerObject);
	TickServer();
	TickServer();

	UE_NET_ASSERT_TRUE(GetServerGroups().GetGroupIndexesOfNetObject(DestructionInfoIndex).IsEmpty());

	const FNetObjectGroup* Group = GetServerGroups().GetGroup(ContainerGroup);
	UE_NET_ASSERT_NE(Group, (const FNetObjectGroup*)nullptr);
	UE_NET_ASSERT_FALSE(Group->Members.Contains(DestructionInfoIndex));
}

UE_NET_TEST_FIXTURE(FTestDestructionInfoFixture, NetGroupSubObjectReusingDestructionInfoIndexReplicatesWithoutEnsure)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerRootObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents());

	UReplicationSystem* ReplicationSystem = Server->GetReplicationSystem();

	// The static object never reaches the client, so the client needs no stably named counterpart to bind on restart.
	UTestReplicatedIrisObject* ServerStaticObject = Server->CreateStablyNamedObject<UTestReplicatedIrisObject>(TEXT("StableObject"));
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerStaticObject->NetRefHandle);
	Server->UpdateAndSend({Client});

	const FNetRefHandle DestructionInfoHandle = StoreDestructionInfo(ServerStaticObject->NetRefHandle);
	const FInternalNetRefIndex DestructionInfoIndex = GetServerInternalIndex(DestructionInfoHandle);
	UE_NET_ASSERT_NE(DestructionInfoIndex, InvalidInternalNetRefIndex);

	Server->GetReplicationBridge()->EndReplication(ServerStaticObject);
	Server->UpdateAndSend({Client});

	Server->GetReplicationBridge()->BeginReplication(ServerStaticObject);
	ReplicationSystem->AddToGroup(ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerStaticObject->NetRefHandle);
	Server->UpdateAndSend({Client});
	Server->UpdateAndSend({Client});

	// Other indices freed by the restart may be reused first, so allocate subobjects until one lands on the destruction info index.
	UTestReplicatedIrisObject* ServerSubObject = nullptr;
	for (int32 Attempt = 0; Attempt < 4 && ServerSubObject == nullptr; ++Attempt)
	{
		UTestReplicatedIrisObject* CandidateSubObject = Server->CreateSubObject(ServerRootObject->NetRefHandle);
		if (GetServerInternalIndex(CandidateSubObject->NetRefHandle) == DestructionInfoIndex)
		{
			ServerSubObject = CandidateSubObject;
		}
	}
	UE_NET_ASSERT_NE(ServerSubObject, (UTestReplicatedIrisObject*)nullptr);

	const FName SubObjectGroupName("TestDestructionInfoSubObjectGroup");
	Server->GetReplicationBridge()->SetSubObjectNetCondition(ServerSubObject->NetRefHandle, COND_NetGroup);
	const FNetObjectGroupHandle SubObjectGroup = ReplicationSystem->GetOrCreateSubObjectFilter(SubObjectGroupName);
	ReplicationSystem->AddToGroup(SubObjectGroup, ServerSubObject->NetRefHandle);
	ReplicationSystem->SetSubObjectFilterStatus(SubObjectGroupName, FConnectionHandle(Client->ConnectionIdOnServer), ENetFilterStatus::Allow);

	{
		FEnsureScope EnsureScope;

		Server->UpdateAndSend({Client});

		UE_NET_ASSERT_EQ(EnsureScope.GetCount(), 0);
	}

	UE_NET_ASSERT_NE(Client->GetReplicationBridge()->GetReplicatedObject(ServerSubObject->NetRefHandle), nullptr);
}

}
