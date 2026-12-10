// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "ReplicatedTestObject.h"
#include "ReplicationSystemServerClientTestFixture.h"

#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Net::Private
{

/**
 * A client instance that opts out of MarkAsGarbage is left unreferenced by the replication system once it detaches,
 * so tests hold it here to keep "was not marked garbage" distinguishable from "was collected".
 */
class FDisableMarkAsGarbageTestFixture : public FReplicationSystemServerClientTestFixture
{
protected:

	/** Makes the object relevant to nobody. Owner filtering is not subject to scope hysteresis, so one update is enough. */
	void FilterOutForEveryone(FNetRefHandle Handle)
	{
		Server->ReplicationSystem->SetFilter(Handle, ToOwnerFilterHandle);
	}

	UReplicatedTestObject* GetClientObject(FReplicationSystemTestClient* Client, FNetRefHandle Handle)
	{
		return Cast<UReplicatedTestObject>(Client->GetReplicationBridge()->GetReplicatedObject(Handle));
	}

	void KeepAlive(UObject* Object)
	{
		KeptAliveObjects.Emplace(Object);
	}

	virtual void TearDown() override
	{
		KeptAliveObjects.Empty();
		FReplicationSystemServerClientTestFixture::TearDown();
	}

private:
	TArray<TStrongObjectPtr<UObject>> KeptAliveObjects;
};

// Without the opt-out both the root object and its subobject are marked garbage when they stop being relevant.
UE_NET_TEST_FIXTURE(FDisableMarkAsGarbageTestFixture, MarkAsGarbageIsAppliedByDefault)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerSubObject = Server->CreateSubObject(ServerRoot->NetRefHandle, 0, 0);

	Server->UpdateAndSend({Client});

	UReplicatedTestObject* ClientRoot = GetClientObject(Client, ServerRoot->NetRefHandle);
	UReplicatedTestObject* ClientSubObject = GetClientObject(Client, ServerSubObject->NetRefHandle);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	KeepAlive(ClientRoot);
	KeepAlive(ClientSubObject);

	FilterOutForEveryone(ServerRoot->NetRefHandle);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(GetClientObject(Client, ServerRoot->NetRefHandle), nullptr);
	UE_NET_ASSERT_FALSE(IsValid(ClientRoot));
	UE_NET_ASSERT_FALSE(IsValid(ClientSubObject));
}

// A root object that opted out keeps itself and every one of its subobjects out of garbage, even though only the root asked for it.
UE_NET_TEST_FIXTURE(FDisableMarkAsGarbageTestFixture, RootObjectOptOutCoversItsSubObjects)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);
	ServerRoot->bDisableMarkAsGarbage = true;

	UTestReplicatedIrisObject* ServerFirstSubObject = Server->CreateSubObject(ServerRoot->NetRefHandle, 0, 0);
	UTestReplicatedIrisObject* ServerSecondSubObject = Server->CreateSubObject(ServerRoot->NetRefHandle, 0, 0);

	Server->UpdateAndSend({Client});

	UReplicatedTestObject* ClientRoot = GetClientObject(Client, ServerRoot->NetRefHandle);
	UReplicatedTestObject* ClientFirstSubObject = GetClientObject(Client, ServerFirstSubObject->NetRefHandle);
	UReplicatedTestObject* ClientSecondSubObject = GetClientObject(Client, ServerSecondSubObject->NetRefHandle);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_NE(ClientFirstSubObject, nullptr);
	UE_NET_ASSERT_NE(ClientSecondSubObject, nullptr);
	KeepAlive(ClientRoot);
	KeepAlive(ClientFirstSubObject);
	KeepAlive(ClientSecondSubObject);

	FilterOutForEveryone(ServerRoot->NetRefHandle);
	Server->UpdateAndSend({Client});

	// Detached from replication, but still live objects the owner is free to reuse.
	UE_NET_ASSERT_EQ(GetClientObject(Client, ServerRoot->NetRefHandle), nullptr);
	UE_NET_ASSERT_TRUE(IsValid(ClientRoot));
	UE_NET_ASSERT_TRUE(IsValid(ClientFirstSubObject));
	UE_NET_ASSERT_TRUE(IsValid(ClientSecondSubObject));
}

// A subobject detached on its own inherits the exemption from its root object, which is still relevant and never detaches.
UE_NET_TEST_FIXTURE(FDisableMarkAsGarbageTestFixture, RootObjectOptOutCoversASubObjectDetachedOnItsOwn)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);
	// Root object does not want to be marked garbage
	ServerRoot->bDisableMarkAsGarbage = true;

	// Sub object does not get marked garbage because of his root
	UTestReplicatedIrisObject* ServerSubObject = Server->CreateSubObject(ServerRoot->NetRefHandle, 0, 0);

	Server->UpdateAndSend({Client});

	UReplicatedTestObject* ClientRoot = GetClientObject(Client, ServerRoot->NetRefHandle);
	UReplicatedTestObject* ClientSubObject = GetClientObject(Client, ServerSubObject->NetRefHandle);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	KeepAlive(ClientRoot);
	KeepAlive(ClientSubObject);

	Server->DestroyObject(ServerSubObject);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_NE(GetClientObject(Client, ServerRoot->NetRefHandle), nullptr);
	UE_NET_ASSERT_EQ(GetClientObject(Client, ServerSubObject->NetRefHandle), nullptr);
	UE_NET_ASSERT_TRUE(IsValid(ClientRoot));
	UE_NET_ASSERT_TRUE(IsValid(ClientSubObject));
}

// The opt-out is per object on the way down: a subobject that opted out does not extend the exemption to its root object.
UE_NET_TEST_FIXTURE(FDisableMarkAsGarbageTestFixture, SubObjectOptOutDoesNotCoverItsRootObject)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);
	// Root Object wants to be marked garbage
	ServerRoot->bDisableMarkAsGarbage = false;

	UTestReplicatedIrisObject* ServerSubObject = Server->CreateSubObject(ServerRoot->NetRefHandle, 0, 0);
	// SubObject does not want to be marked garbage
	ServerSubObject->bDisableMarkAsGarbage = true;

	Server->UpdateAndSend({Client});

	UReplicatedTestObject* ClientRoot = GetClientObject(Client, ServerRoot->NetRefHandle);
	UReplicatedTestObject* ClientSubObject = GetClientObject(Client, ServerSubObject->NetRefHandle);
	UE_NET_ASSERT_NE(ClientRoot, nullptr);
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	KeepAlive(ClientRoot);
	KeepAlive(ClientSubObject);

	FilterOutForEveryone(ServerRoot->NetRefHandle);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_FALSE(IsValid(ClientRoot));
	UE_NET_ASSERT_TRUE(IsValid(ClientSubObject));
}

// A subobject detached on its own, with its root object still relevant, goes through a different bridge path than a root object detach.
UE_NET_TEST_FIXTURE(FDisableMarkAsGarbageTestFixture, SubObjectOptOutIsHonoredWhileRootObjectStaysRelevant)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);

	UTestReplicatedIrisObject* ServerExemptSubObject = Server->CreateSubObject(ServerRoot->NetRefHandle, 0, 0);
	ServerExemptSubObject->bDisableMarkAsGarbage = true;

	UTestReplicatedIrisObject* ServerOtherSubObject = Server->CreateSubObject(ServerRoot->NetRefHandle, 0, 0);

	Server->UpdateAndSend({Client});

	UReplicatedTestObject* ClientExemptSubObject = GetClientObject(Client, ServerExemptSubObject->NetRefHandle);
	UReplicatedTestObject* ClientOtherSubObject = GetClientObject(Client, ServerOtherSubObject->NetRefHandle);
	UE_NET_ASSERT_NE(ClientExemptSubObject, nullptr);
	UE_NET_ASSERT_NE(ClientOtherSubObject, nullptr);
	KeepAlive(ClientExemptSubObject);
	KeepAlive(ClientOtherSubObject);

	Server->DestroyObject(ServerExemptSubObject);
	Server->DestroyObject(ServerOtherSubObject);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_NE(GetClientObject(Client, ServerRoot->NetRefHandle), nullptr);
	UE_NET_ASSERT_TRUE(IsValid(ClientExemptSubObject));
	UE_NET_ASSERT_FALSE(IsValid(ClientOtherSubObject));
}

// The opt-out is not specific to losing relevancy: a server side end of replication must not mark the instance garbage either.
UE_NET_TEST_FIXTURE(FDisableMarkAsGarbageTestFixture, RootObjectOptOutIsHonoredWhenReplicationEnds)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerExemptRoot = Server->CreateObject(0, 0);
	ServerExemptRoot->bDisableMarkAsGarbage = true;

	UTestReplicatedIrisObject* ServerOtherRoot = Server->CreateObject(0, 0);

	Server->UpdateAndSend({Client});

	UReplicatedTestObject* ClientExemptRoot = GetClientObject(Client, ServerExemptRoot->NetRefHandle);
	UReplicatedTestObject* ClientOtherRoot = GetClientObject(Client, ServerOtherRoot->NetRefHandle);
	UE_NET_ASSERT_NE(ClientExemptRoot, nullptr);
	UE_NET_ASSERT_NE(ClientOtherRoot, nullptr);
	KeepAlive(ClientExemptRoot);
	KeepAlive(ClientOtherRoot);

	Server->DestroyObject(ServerExemptRoot);
	Server->DestroyObject(ServerOtherRoot);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_TRUE(IsValid(ClientExemptRoot));
	UE_NET_ASSERT_FALSE(IsValid(ClientOtherRoot));
}

// An object that opted out can be replicated again after being detached, and the flag survives the round trip.
UE_NET_TEST_FIXTURE(FDisableMarkAsGarbageTestFixture, ExemptObjectCanReplicateAgainAfterDetach)
{
	FReplicationSystemTestClient* Client = CreateClient();

	UTestReplicatedIrisObject* ServerRoot = Server->CreateObject(0, 0);
	ServerRoot->bDisableMarkAsGarbage = true;

	Server->UpdateAndSend({Client});

	UReplicatedTestObject* FirstClientRoot = GetClientObject(Client, ServerRoot->NetRefHandle);
	UE_NET_ASSERT_NE(FirstClientRoot, nullptr);
	KeepAlive(FirstClientRoot);

	FilterOutForEveryone(ServerRoot->NetRefHandle);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_EQ(GetClientObject(Client, ServerRoot->NetRefHandle), nullptr);
	UE_NET_ASSERT_TRUE(IsValid(FirstClientRoot));

	Server->ReplicationSystem->SetFilter(ServerRoot->NetRefHandle, InvalidNetObjectFilterHandle);
	Server->UpdateAndSend({Client});

	// The client instantiates a new instance rather than rebinding the detached one, and that instance is exempt too.
	UReplicatedTestObject* SecondClientRoot = GetClientObject(Client, ServerRoot->NetRefHandle);
	UE_NET_ASSERT_NE(SecondClientRoot, nullptr);
	UE_NET_ASSERT_NE(SecondClientRoot, FirstClientRoot);
	KeepAlive(SecondClientRoot);

	FilterOutForEveryone(ServerRoot->NetRefHandle);
	Server->UpdateAndSend({Client});

	UE_NET_ASSERT_TRUE(IsValid(SecondClientRoot));
}

} // end namespace UE::Net::Private
