// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReplicationSystemServerClientTestFixture.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilterDefinitions.h"
#include "Iris/ReplicationSystem/Filtering/ReplicationFilteringConfig.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Tests/ReplicationSystem/Filtering/MockNetObjectFilter.h"
#include "Tests/ScopedCDOProperty.h"
#include "NetBlob/PartialNetBlobTestFixture.h"

namespace UE::Net::Private
{
	
// Use this fixture for all tests in this file regardless of whether the test requires it or not. That makes it easy to only run or never run these tests.
class FTestFilteredDependentObjectFixture : public FReplicationSystemServerClientTestFixture
{
protected:
	virtual void SetUp() override
	{
		InitFilterDefinitions();
		FReplicationSystemServerClientTestFixture::SetUp();
		InitFilterHandles();
	}

	virtual void TearDown() override
	{
		FReplicationSystemServerClientTestFixture::TearDown();
		RestoreFilterDefinitions();
	}

	void SetMockFilterStatus(UE::Net::ENetFilterStatus FilterStatus)
	{
		UMockNetObjectFilter::FFunctionCallSetup CallSetup;
		CallSetup.AddObject.bReturnValue = true;
		CallSetup.Filter.bFilterOutByDefault = FilterStatus == UE::Net::ENetFilterStatus::Disallow;
		MockFilter->SetFunctionCallSetup(CallSetup);
	}

	FNetObjectFilterHandle NotRoutedFilterHandle = InvalidNetObjectFilterHandle;
	FNetObjectFilterHandle MockFilterHandle = InvalidNetObjectFilterHandle;
	TObjectPtr<UMockNetObjectFilter> MockFilter = nullptr;

private:
	void InitFilterDefinitions()
	{
		const UClass* NetObjectFilterDefinitionsClass = UNetObjectFilterDefinitions::StaticClass();
		const FProperty* DefinitionsProperty = NetObjectFilterDefinitionsClass->FindPropertyByName("NetObjectFilterDefinitions");
		check(DefinitionsProperty != nullptr);

		// Save CDO state.
		UNetObjectFilterDefinitions* FilterDefinitions = GetMutableDefault<UNetObjectFilterDefinitions>();
		DefinitionsProperty->CopyCompleteValue(&OriginalFilterDefinitions, (void*)(UPTRINT(FilterDefinitions) + DefinitionsProperty->GetOffset_ForInternal()));

		// Modify definitions to only include our filters. 
		TArray<FNetObjectFilterDefinition> NewFilterDefinitions;
		{
			FNetObjectFilterDefinition& NotRoutedDefinition = NewFilterDefinitions.Emplace_GetRef();
			NotRoutedDefinition.FilterName = "NotRouted";
			NotRoutedDefinition.ClassName = "/Script/IrisCore.FilterOutNetObjectFilter";
			NotRoutedDefinition.ConfigClassName = "/Script/IrisCore.NetObjectGridFilterConfig";
		}

		{
			FNetObjectFilterDefinition& MockDefinition = NewFilterDefinitions.Emplace_GetRef();
			MockDefinition.FilterName = "MockFilter";
			MockDefinition.ClassName = "/Script/ReplicationSystemTestPlugin.MockNetObjectFilter";
			MockDefinition.ConfigClassName = "/Script/ReplicationSystemTestPlugin.MockNetObjectFilterConfig";
		}

		DefinitionsProperty->CopyCompleteValue((void*)(UPTRINT(FilterDefinitions) + DefinitionsProperty->GetOffset_ForInternal()), &NewFilterDefinitions);
	}

	void RestoreFilterDefinitions()
	{
		// Restore CDO state from the saved state.
		const UClass* NetObjectFilterDefinitionsClass = UNetObjectFilterDefinitions::StaticClass();
		const FProperty* DefinitionsProperty = NetObjectFilterDefinitionsClass->FindPropertyByName("NetObjectFilterDefinitions");
		UNetObjectFilterDefinitions* FilterDefinitions = GetMutableDefault<UNetObjectFilterDefinitions>();
		DefinitionsProperty->CopyCompleteValue((void*)(UPTRINT(FilterDefinitions) + DefinitionsProperty->GetOffset_ForInternal()), &OriginalFilterDefinitions);
		OriginalFilterDefinitions.Empty();

		NotRoutedFilterHandle = InvalidNetObjectFilterHandle;
		MockFilterHandle = InvalidNetObjectFilterHandle;
		MockFilter = nullptr;
	}

	void InitFilterHandles()
	{
		NotRoutedFilterHandle = Server->GetReplicationSystem()->GetFilterHandle("NotRouted");
		MockFilterHandle = Server->GetReplicationSystem()->GetFilterHandle("MockFilter");
		MockFilter = Cast<UMockNetObjectFilter>(Server->GetReplicationSystem()->GetFilter("MockFilter"));
	}

private:
	TArray<FNetObjectFilterDefinition> OriginalFilterDefinitions;
};

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectDroppedDataIsRetransmitted)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);

	// Spawn second object on server add as a dependent object
	UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject(0, 0);
	
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Trigger replication
	ServerObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);
	ServerDependentObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Store Pointer to objects
	UTestReplicatedIrisObject* ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UTestReplicatedIrisObject* ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);
	UE_NET_ASSERT_EQ(ServerDependentObject->IntA, ClientDependentObject->IntA);

	// Modify the value of dependent object only
	ServerDependentObject->IntA = 2;

	// Send and do not deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, false);
	Server->PostSendUpdate();

	// Verify that the final state was applied to dependent object 
	UE_NET_ASSERT_NE(ServerDependentObject->IntA, ClientDependentObject->IntA);

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that the final state was applied to dependent object 
	UE_NET_ASSERT_EQ(ServerDependentObject->IntA, ClientDependentObject->IntA);
}

// Re-adding an existing dependency with the same scheduling hint changes nothing, and one removal clears it.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestAddingExistingDependentObjectAgainIsNoOp)
{
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
	FNetRefHandleManager& NetRefHandleManager = Server->ReplicationSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();

	UTestReplicatedIrisObject* ServerObject = Server->CreateObject();
	UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject();

	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	const EAddDependentObjectResult Result = NetRefHandleManager.AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle, EDependentObjectSchedulingHint::Default);
	UE_NET_ASSERT_EQ(unsigned(Result), unsigned(EAddDependentObjectResult::AlreadyDependent));

	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	const FInternalNetRefIndex DependentInternalIndex = NetRefHandleManager.GetInternalIndex(ServerDependentObject->NetRefHandle);
	UE_NET_ASSERT_EQ(NetRefHandleManager.GetDependentObjectParents(DependentInternalIndex).Num(), 1);

	Bridge->RemoveDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);
	UE_NET_ASSERT_TRUE(NetRefHandleManager.GetDependentObjectParents(DependentInternalIndex).IsEmpty());
}

// Dependent objects
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectWithZeroPrioOnlyReplicatesWithParent)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);

	// Filter out Server object to start with
	FNetObjectGroupHandle FilterGroup = ReplicationSystem->CreateGroup(NAME_None);
	ReplicationSystem->AddExclusionFilterGroup(FilterGroup);
	ReplicationSystem->AddToGroup(FilterGroup, ServerObject->NetRefHandle);

	// Setup dependent object to only replicate with ServerObject
	UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject(0, 0);
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 0.f);
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Objects should not be created on client
	UTestReplicatedIrisObject* ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UTestReplicatedIrisObject* ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UE_NET_ASSERT_EQ(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientDependentObject, nullptr);

	// Enable 
	ReplicationSystem->SetGroupFilterStatus(FilterGroup, ENetFilterStatus::Allow);

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Objects should now exist on client
	ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);
}

// Chained dependent objects
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestChainedDependentObjectWithZeroPrio)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);

	// Filter out Server object to start with
	FNetObjectGroupHandle FilterGroup = ReplicationSystem->CreateGroup(NAME_None);
	ReplicationSystem->AddExclusionFilterGroup(FilterGroup);
	ReplicationSystem->AddToGroup(FilterGroup, ServerObject->NetRefHandle);

	// Setup dependent object to only replicate with ServerObject
	UTestReplicatedIrisObject* ServerDependentObject0 = Server->CreateObject(0, 0);
	UTestReplicatedIrisObject* ServerDependentObject1 = Server->CreateObject(0, 0);
	
	ReplicationSystem->SetStaticPriority(ServerDependentObject0->NetRefHandle, 0.f);
	ReplicationSystem->SetStaticPriority(ServerDependentObject1->NetRefHandle, 0.f);
	
	// Setup dependency chain
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject0->NetRefHandle);
	Bridge->AddDependentObject(ServerDependentObject0->NetRefHandle, ServerDependentObject1->NetRefHandle);

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Objects should not be created on client
	UTestReplicatedIrisObject* ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UTestReplicatedIrisObject* ClientDependentObject0 = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject0->NetRefHandle));
	UTestReplicatedIrisObject* ClientDependentObject1 = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject1->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientDependentObject0, nullptr);
	UE_NET_ASSERT_EQ(ClientDependentObject1, nullptr);

	// Enable the parent
	ReplicationSystem->SetGroupFilterStatus(FilterGroup, ENetFilterStatus::Allow);

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that dependent object now is created
	ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	ClientDependentObject0 = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject0->NetRefHandle));
	ClientDependentObject1 = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject1->NetRefHandle));
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject0, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject1, nullptr);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectPollFrequency)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(0, 0);

	// Spawn second object on server that later will be added as a dependent object
	// With high PollFramePeriod so that it will not replicate in a while unless it is a dependent
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = Server->ConvertPollPeriodIntoFrequency(255U);
	UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject(Params);

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Store Pointer to objects and verify state after initial replication
	UTestReplicatedIrisObject* ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UTestReplicatedIrisObject* ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientObject->IntA, ServerObject->IntA);
	UE_NET_ASSERT_EQ(ClientDependentObject->IntA, ServerDependentObject->IntA);

	// Trigger replication

	constexpr uint32 MaxIterationCount = 256;
	uint32 It = 0;
	for (const uint32 EndIt = MaxIterationCount; It < EndIt; ++It)
	{
		ServerObject->IntA += 1;
		ServerDependentObject->IntA += 1;

		// Send and deliver packet
		Server->NetUpdate();
		Server->SendAndDeliverTo(Client, true);
		Server->PostSendUpdate();

		UE_NET_ASSERT_EQ(ServerObject->IntA, ClientObject->IntA);

		// Verify that only the server object has been updated
		if (ClientDependentObject->IntA != ServerDependentObject->IntA)
		{
			break;
		}
	}
	// At some point the object is expected not to be polled
	UE_NET_ASSERT_LT(It, MaxIterationCount);

	// Add dependency
	Server->ReplicationBridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	// Change a value on owner
	ServerObject->IntA += 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// We now expect both objects to be in sync
	UE_NET_ASSERT_EQ(ClientObject->IntA, ServerObject->IntA);
	UE_NET_ASSERT_EQ(ClientDependentObject->IntA, ServerDependentObject->IntA);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestNestedDependentObjectsArePolledWithParent)
{
	FReplicationSystemTestClient* Client = CreateClient();
	const FNetRefHandleManager& NetRefHandleManager = Server->ReplicationSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();
	auto GetInternalIndex = [&NetRefHandleManager](const UTestReplicatedIrisObject* Object) { return NetRefHandleManager.GetInternalIndex(Object->NetRefHandle); };

	UObjectReplicationBridge::FRootObjectReplicationParams RarelyPolledParams;
	RarelyPolledParams.PollFrequency = Server->ConvertPollPeriodIntoFrequency(255U);

	// Internal indices follow the creation order. This nested parent follows its parent in the same word.
	UTestReplicatedIrisObject* ServerParent = Server->CreateObject();
	UTestReplicatedIrisObject* ServerDependentOfNestedParent = Server->CreateObject(RarelyPolledParams);
	UTestReplicatedIrisObject* ServerNestedParent = Server->CreateObject(RarelyPolledParams);

	// This nested parent is in a word before the one of its parent.
	UTestReplicatedIrisObject* ServerDependentOfEarlierNestedParent = Server->CreateObject(RarelyPolledParams);
	UTestReplicatedIrisObject* ServerEarlierNestedParent = Server->CreateObject(RarelyPolledParams);
	for (uint32 FillerIt = 0U; FillerIt < FNetBitArrayBase::WordBitCount; ++FillerIt)
	{
		Server->CreateObject();
	}
	UTestReplicatedIrisObject* ServerLaterParent = Server->CreateObject();

	// This nested parent is in a word after the one of its parent.
	UTestReplicatedIrisObject* ServerLaterNestedParent = Server->CreateObject(RarelyPolledParams);
	UTestReplicatedIrisObject* ServerDependentOfLaterNestedParent = Server->CreateObject(RarelyPolledParams);

	// Shows that the dependent objects are polled because of their parents.
	UTestReplicatedIrisObject* ServerUnrelatedObject = Server->CreateObject(RarelyPolledParams);

	Server->ReplicationBridge->AddDependentObject(ServerParent->NetRefHandle, ServerNestedParent->NetRefHandle);
	Server->ReplicationBridge->AddDependentObject(ServerNestedParent->NetRefHandle, ServerDependentOfNestedParent->NetRefHandle);
	Server->ReplicationBridge->AddDependentObject(ServerLaterParent->NetRefHandle, ServerEarlierNestedParent->NetRefHandle);
	Server->ReplicationBridge->AddDependentObject(ServerEarlierNestedParent->NetRefHandle, ServerDependentOfEarlierNestedParent->NetRefHandle);
	Server->ReplicationBridge->AddDependentObject(ServerParent->NetRefHandle, ServerLaterNestedParent->NetRefHandle);
	Server->ReplicationBridge->AddDependentObject(ServerLaterNestedParent->NetRefHandle, ServerDependentOfLaterNestedParent->NetRefHandle);

	UE_NET_ASSERT_LT(GetInternalIndex(ServerParent), GetInternalIndex(ServerNestedParent));
	UE_NET_ASSERT_EQ(GetInternalIndex(ServerParent) / FNetBitArrayBase::WordBitCount, GetInternalIndex(ServerNestedParent) / FNetBitArrayBase::WordBitCount);
	UE_NET_ASSERT_LT(GetInternalIndex(ServerEarlierNestedParent) / FNetBitArrayBase::WordBitCount, GetInternalIndex(ServerLaterParent) / FNetBitArrayBase::WordBitCount);
	UE_NET_ASSERT_LT(GetInternalIndex(ServerParent) / FNetBitArrayBase::WordBitCount, GetInternalIndex(ServerLaterNestedParent) / FNetBitArrayBase::WordBitCount);

	Server->UpdateAndSend({ Client });

	const UTestReplicatedIrisObject* RarelyPolledDependentObjects[] = { ServerNestedParent, ServerDependentOfNestedParent, ServerEarlierNestedParent, ServerDependentOfEarlierNestedParent, ServerLaterNestedParent, ServerDependentOfLaterNestedParent };
	constexpr uint32 FrameCount = 8U;
	uint32 UnrelatedObjectPollCount = 0U;
	for (uint32 FrameIt = 0U; FrameIt < FrameCount; ++FrameIt)
	{
		Server->NetUpdate();

		const FNetBitArrayView PolledObjects = NetRefHandleManager.GetPolledObjectsInternalIndices();
		for (const UTestReplicatedIrisObject* DependentObject : RarelyPolledDependentObjects)
		{
			UE_NET_ASSERT_TRUE(PolledObjects.GetBit(GetInternalIndex(DependentObject)));
		}
		UnrelatedObjectPollCount += PolledObjects.GetBit(GetInternalIndex(ServerUnrelatedObject)) ? 1U : 0U;

		Server->SendAndDeliverTo(Client, true);
		Server->PostSendUpdate();
	}

	UE_NET_ASSERT_LT(UnrelatedObjectPollCount, FrameCount);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectPollWithDirtyParent)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UObjectReplicationBridge::FRootObjectReplicationParams Params;

	// Setup different poll frequencies for the objects
	Params.PollFrequency = Server->ConvertPollPeriodIntoFrequency(10U);
	UTestReplicatedIrisObject* ServerObject0 = Server->CreateObject(Params);

	Params.PollFrequency = Server->ConvertPollPeriodIntoFrequency(20U);
	UTestReplicatedIrisObject* ServerObject1 = Server->CreateObject(Params);

	// Spawn second object on server that later will be added as a dependent object
	Params.PollFrequency = Server->ConvertPollPeriodIntoFrequency(40U);
	UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject(Params);



	// Add dependent object to both server objects
	Server->ReplicationBridge->AddDependentObject(ServerObject0->NetRefHandle, ServerDependentObject->NetRefHandle);
	Server->ReplicationBridge->AddDependentObject(ServerObject1->NetRefHandle, ServerDependentObject->NetRefHandle);

	// Send and deliver packet, All objects are polled and replicated
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify state after initial replication
	UTestReplicatedIrisObject* ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UTestReplicatedIrisObject* ClientObject0 = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject0->NetRefHandle));
	UTestReplicatedIrisObject* ClientObject1 = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject1->NetRefHandle));

	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);
	UE_NET_ASSERT_NE(ClientObject0, nullptr);
	UE_NET_ASSERT_NE(ClientObject1, nullptr);
	UE_NET_ASSERT_EQ(ClientDependentObject->IntA, 0);

	const uint32 TickCount = 256;
	int PrevRcvdValue = 0;
	uint32 RepCount0 = 0U;
	uint32 RepCount1 = 0U;
	uint32 RepCountDependent = 0U;

	for (uint32 CurrentFrame = 1U; CurrentFrame < TickCount; ++CurrentFrame)
	{
		ServerObject0->IntA = CurrentFrame;
		ServerObject1->IntA = CurrentFrame;
		ServerDependentObject->IntA = CurrentFrame;

		// Send and deliver packet
		Server->NetUpdate();
		Server->SendAndDeliverTo(Client, true);
		Server->PostSendUpdate();

		const int RcvdValue = ClientDependentObject->IntA;
		if (RcvdValue != PrevRcvdValue)
		{
			if (RcvdValue == ClientObject0->IntA)
			{
				++RepCount0;
			}
			if (RcvdValue == ClientObject1->IntA)
			{
				++RepCount1;
			}
			++RepCountDependent;
		}
		PrevRcvdValue = RcvdValue;		
	}
	// We expect the dependent object to have replicated more often than the parents
	UE_NET_ASSERT_GE(RepCountDependent, RepCount0);
	UE_NET_ASSERT_GE(RepCountDependent, RepCount1);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectIsPolledIfParentIsMarkedDirty)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = Server->ConvertPollPeriodIntoFrequency(14U);
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(Params);

	// Spawn second object add it as a dependency and bump poll period
	Params.PollFrequency = Server->ConvertPollPeriodIntoFrequency(30U);
	UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject(Params);
	Server->ReplicationBridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Store Pointer to objects and verify state after initial replication
	UTestReplicatedIrisObject* ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UTestReplicatedIrisObject* ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	// Modify data until none of the objects are replicated, due to the set polling frequencies.
	constexpr uint32 MaxIterationCount = 32;
	uint32 It = 0;
	for (const uint32 EndIt = MaxIterationCount; It < EndIt; ++It)
	{
		ServerObject->IntA += 1;
		ServerDependentObject->IntA += 1;

		// Send and deliver packet
		Server->NetUpdate();
		Server->SendAndDeliverTo(Client, true);
		Server->PostSendUpdate();

		// Verify that nothing replicated
		if (ClientObject->IntA != ServerObject->IntA && ClientDependentObject->IntA != ServerDependentObject->IntA)
		{
			break;
		}
	}
	// If we hit this assert then it's likely the poll frequency limiter is broken.
	UE_NET_ASSERT_LT(It, MaxIterationCount);

	// Mark dependent dirty
	ReplicationSystem->ForceNetUpdate(ServerDependentObject->NetRefHandle);

	// Send and deliver packet, we expect dependent object to have replicated 
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	UE_NET_EXPECT_NE(ClientObject->IntA, ServerObject->IntA);
	// Verify that dependent object has replicated
	UE_NET_ASSERT_EQ(ClientDependentObject->IntA, ServerDependentObject->IntA);

	// Modify data
	ServerObject->IntA += 2;
	ServerDependentObject->IntA += 2;

	// Mark parent dirty
	ReplicationSystem->ForceNetUpdate(ServerObject->NetRefHandle);

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that both objects have replicated
	UE_NET_ASSERT_EQ(ClientObject->IntA, ServerObject->IntA);
	UE_NET_ASSERT_EQ(ClientDependentObject->IntA, ServerDependentObject->IntA);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectScheduledAfterParent)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Spawn dependent object
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	// Set prio to only replicate with parent
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 0.f);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that objects have replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);

	// Verify that they have replicated in expected order for initial objects
	UE_NET_ASSERT_GT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);

	// Modify both parent and dependent
	ServerObject->IntA = 1;
	ServerDependentObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that they have replicated in expected order 
	UE_NET_ASSERT_GT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectScheduledBeforeParent)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Spawn dependent object
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle, EDependentObjectSchedulingHint::ScheduleBeforeParent);

	// Set prio to only replicate with parent
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 0.f);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that objects have replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);

	// Verify that they have replicated in expected order for initial objects
	UE_NET_ASSERT_LT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);

	// Modify both parent and dependent
	ServerObject->IntA = 1;
	ServerDependentObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that they have replicated in expected order
	UE_NET_ASSERT_LT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectScheduledBeforeParentIfInitialState)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Spawn dependent object
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle, EDependentObjectSchedulingHint::ScheduleBeforeParentIfInitialState);

	// Set prio to only replicate with parent
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 0.f);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that objects have replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);

	// Verify that they have replicated in expected order for initial objects
	UE_NET_ASSERT_LT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);

	// Modify both parent and dependent
	ServerObject->IntA = 1;
	ServerDependentObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that they have replicated in expected order
	UE_NET_ASSERT_GT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestNestedDependentObjectScheduledBeforeParent)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn objects on server, abusing some assumptions about scheduling order based on assigned internal indices to try out ordering of dependent objects
	UReplicatedSubObjectOrderObject* ServerNestedDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Setup dependent object and nested dependent object to both replicate before the parent
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle, EDependentObjectSchedulingHint::ScheduleBeforeParent);
	Bridge->AddDependentObject(ServerDependentObject->NetRefHandle, ServerNestedDependentObject->NetRefHandle, EDependentObjectSchedulingHint::ScheduleBeforeParent);

	// Set static prio to only replicate with parent
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 0.f);
	ReplicationSystem->SetStaticPriority(ServerNestedDependentObject->NetRefHandle, 0.f);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that objects have replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientNestedDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerNestedDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);
	UE_NET_ASSERT_NE(ClientNestedDependentObject, nullptr);

	// Verify that they have replicated in expected order for initial objects
	UE_NET_ASSERT_LT(ClientNestedDependentObject->LastRepOrderCounter, ClientDependentObject->LastRepOrderCounter);
	UE_NET_ASSERT_LT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);

	// Modify both parent and dependent
	ServerObject->IntA = 1;
	ServerDependentObject->IntA = 1;
	ServerNestedDependentObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that they have replicated in expected order 
	UE_NET_ASSERT_LT(ClientNestedDependentObject->LastRepOrderCounter, ClientDependentObject->LastRepOrderCounter);
	UE_NET_ASSERT_LT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestNestedDependentObjectScheduledBeforeParents)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn objects on server, abusing some assumptions about scheduling order based on assigned internal indices to try out ordering of dependent objects
	UReplicatedSubObjectOrderObject* ServerNestedDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Setup dependent object with a nested dependent object that is replicating before its parent
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);
	Bridge->AddDependentObject(ServerDependentObject->NetRefHandle, ServerNestedDependentObject->NetRefHandle, EDependentObjectSchedulingHint::ScheduleBeforeParent);

	// Set static prio to only replicate with parent
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 0.f);
	ReplicationSystem->SetStaticPriority(ServerNestedDependentObject->NetRefHandle, 0.f);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that objects have replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientNestedDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerNestedDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);
	UE_NET_ASSERT_NE(ClientNestedDependentObject, nullptr);

	// Verify that they have replicated in expected order for initial objects
	UE_NET_ASSERT_LT(ClientNestedDependentObject->LastRepOrderCounter, ClientDependentObject->LastRepOrderCounter);
	UE_NET_ASSERT_LT(ClientObject->LastRepOrderCounter, ClientDependentObject->LastRepOrderCounter);

	// Modify both parent and dependent
	ServerObject->IntA = 1;
	ServerDependentObject->IntA = 1;
	ServerNestedDependentObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that they have replicated in expected order 
	UE_NET_ASSERT_LT(ClientNestedDependentObject->LastRepOrderCounter, ClientDependentObject->LastRepOrderCounter);
	UE_NET_ASSERT_LT(ClientObject->LastRepOrderCounter, ClientDependentObject->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestLateAddedNestedDependentObjectScheduledBeforeParents)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn objects on server, abusing some assumptions about scheduling order based on assigned internal indices to try out ordering of dependent objects
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Setup dependent object with a nested dependent object that is replicating before its parent
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	// Set static prio to only replicate with parent
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 0.f);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that objects have replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);

	// Verify that they have replicated in expected order for initial objects
	UE_NET_ASSERT_LT(ClientObject->LastRepOrderCounter, ClientDependentObject->LastRepOrderCounter);

	// Create new dependent object
	UReplicatedSubObjectOrderObject* ServerNestedDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	Bridge->AddDependentObject(ServerDependentObject->NetRefHandle, ServerNestedDependentObject->NetRefHandle, EDependentObjectSchedulingHint::ScheduleBeforeParent);
	ReplicationSystem->SetStaticPriority(ServerNestedDependentObject->NetRefHandle, 0.f);

	// Modify parent to trigger replication of new dependent object
	ServerObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that new dependent object has been created
	UReplicatedSubObjectOrderObject* ClientNestedDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerNestedDependentObject->NetRefHandle));
	UE_NET_ASSERT_NE(ClientNestedDependentObject, nullptr);

	// Verify that they have replicated in expected order 
	UE_NET_ASSERT_LT(ClientNestedDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestLateAddedNestedDependentObjectPendingWaitOnCreateConfirmation)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn objects on server
	UReplicatedSubObjectOrderObject* ServerSharedDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Set static prio to only replicate with parent
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 1.f);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Create server object
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Add same dependent to both ServerObject and ServerDependentObject
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerSharedDependentObject->NetRefHandle);
	Bridge->AddDependentObject(ServerDependentObject->NetRefHandle, ServerSharedDependentObject->NetRefHandle);

	// Send data
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that objects have replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientSharedDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerSharedDependentObject->NetRefHandle));
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectIsFilteredOutTogetherWithParent)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn objects on server
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{});
	UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{});
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	// Dynamically filter out dependent object
	ReplicationSystem->SetFilter(ServerDependentObject->NetRefHandle, NotRoutedFilterHandle);

	// Add parent object to MockFilter so we can filter in/out as desired.
	SetMockFilterStatus(UE::Net::ENetFilterStatus::Allow);
	ReplicationSystem->SetFilter(ServerObject->NetRefHandle, MockFilterHandle);

	// Send data
	Server->UpdateAndSend({Client});

	// Verify that objects have replicated
	UTestReplicatedIrisObject* ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UTestReplicatedIrisObject* ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);

	// Filter out parent object. Dependent object should be filtered out as well due to being filtered out by default.
	SetMockFilterStatus(UE::Net::ENetFilterStatus::Disallow);

	// Send data
	Server->UpdateAndSend({Client});

	// Both parent and dependent should now be filtered out.
	ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UE_NET_ASSERT_EQ(ClientObject, nullptr);
	ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UE_NET_ASSERT_EQ(ClientDependentObject, nullptr);

	// Restore filtering such that both objects are expected to be replicated again.
	SetMockFilterStatus(UE::Net::ENetFilterStatus::Allow);

	// Send data
	Server->UpdateAndSend({Client});

	ClientObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	ClientDependentObject = Cast<UTestReplicatedIrisObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestDependentObjectScheduledBeforeParentWithHighPriority)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Spawn dependent object
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	Bridge->AddDependentObject(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle, EDependentObjectSchedulingHint::ScheduleBeforeParent);

	// Set prio to only replicate with parent
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 0.f);

	// Set high prio on parent
	const float VeryHighPriority = 1.0E7f;
	ReplicationSystem->SetStaticPriority(ServerObject->NetRefHandle, VeryHighPriority);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that objects have replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);

	// Verify that they have replicated in expected order for initial objects
	UE_NET_ASSERT_LT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);

	// Modify both parent and dependent
	ServerObject->IntA = 1;
	ServerDependentObject->IntA = 1;

	// Send and deliver packet
	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true);
	Server->PostSendUpdate();

	// Verify that they have replicated in expected order
	UE_NET_ASSERT_LT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestCreationDependencyCreationOrder)
{
	//LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::VeryVerbose);
	TGuardConsoleVariable<bool> CVarOverride(TEXT("net.Iris.ScheduleCreationDependenciesFirst"), true);

	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Spawn object with a creation dependency on ServerObject
	UReplicatedSubObjectOrderObject* ServerDependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	Bridge->AddCreationDependencyLink(ServerObject->NetRefHandle, ServerDependentObject->NetRefHandle);

	// Set low prio in parent
	ReplicationSystem->SetStaticPriority(ServerObject->NetRefHandle, 0.1f);

	// Set higher prio on dependent object to make it more important than parent, so that it will accrue scheduling priority faster
	ReplicationSystem->SetStaticPriority(ServerDependentObject->NetRefHandle, 10.f);

	// Set mini packet size to fail replication and accrue higher scheduling priorities
	Server->SetMaxSendPacketSize(16);

	// Send and deliver packet
	Server->UpdateAndSend({Client});

	// Verify that objects have not replicated
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	UE_NET_ASSERT_EQ(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientDependentObject, nullptr);

	// Restore packet size
	Server->SetMaxSendPacketSize(2048);

	// Reset RepOrderCounter
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	// Send and deliver packet
	Server->UpdateAndSend({Client});

	// Verify that objects have replicated
	ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));

	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_NE(ClientDependentObject, nullptr);

	// Parent should have replicated before ClientDependentObject
	UE_NET_ASSERT_GT(ClientDependentObject->LastRepOrderCounter, ClientObject->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestNestedCreationDependenciesCreationOrder)
{
	//LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::VeryVerbose);
	TGuardConsoleVariable<bool> CVarOverride(TEXT("net.Iris.ScheduleCreationDependenciesFirst"), true);

	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn object on server
	UReplicatedSubObjectOrderObject* ServerObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	ServerObject->IntA = 0U;

	TArray<UReplicatedSubObjectOrderObject*> Objects;
	Objects.Add(ServerObject);

	// Set low prio in parent
	ReplicationSystem->SetStaticPriority(ServerObject->NetRefHandle, 0.1f);

	// Spawn a bunch of dependent objects, setting prio
	const int32 DependentObjectCount = 32;

	for (uint32 ObjectIndex = 1U; ObjectIndex < DependentObjectCount; ++ObjectIndex)
	{
		UReplicatedSubObjectOrderObject* DependentObject = Server->CreateObject<UReplicatedSubObjectOrderObject>();
		DependentObject->IntA = ObjectIndex;

		// Increasing prio
		const float Prio = (float)ObjectIndex * 1.0f;
		ReplicationSystem->SetStaticPriority(DependentObject->NetRefHandle, Prio);

		// Set up a nested creation dependency chain
		Bridge->AddCreationDependencyLink(Objects.Last()->NetRefHandle, DependentObject->NetRefHandle);

		Objects.Add(DependentObject);
	}

	// Set mini packet size to fail replication and accrue higher scheduling priorities
	Server->SetMaxSendPacketSize(16);

	// Send and deliver packet
	Server->UpdateAndSend({Client});

	// Restore packet size.
	Server->SetMaxSendPacketSize(2048);

	const int32 StartSpawnedObjectsCount =  Client->CreatedObjects.Num();

	// Reset RepOrderCounter, important as this is a shared static.
	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;
	
	// Send packets until objects are created
	int MaxRetryCount = 32;
	do 
	{
		Server->UpdateAndSend({Client});
		--MaxRetryCount;
	}
	while ((Client->CreatedObjects.Num() < (DependentObjectCount + StartSpawnedObjectsCount)) && MaxRetryCount > 0);

	// Verify replication order (even if it is not guaranteed if objects are scheduled independently, but for the context of this test it is)
	UReplicatedSubObjectOrderObject* ClientObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle));
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	
	TArray<UReplicatedSubObjectOrderObject*> ClientObjects;
	for (UReplicatedSubObjectOrderObject* ServerDependentObject : Objects)
	{
		UReplicatedSubObjectOrderObject* ClientDependentObject = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerDependentObject->NetRefHandle));
		UE_NET_ASSERT_NE(ClientDependentObject, nullptr);
		UE_NET_ASSERT_EQ(ClientDependentObject->LastRepOrderCounter, (uint32)ClientDependentObject->IntA + 1);
		ClientObjects.Add(ClientDependentObject);
	}
}

// Two objects joined only by a creation dependency and given the same priority. A creation dependency
// orders the pair while the parent is still unsent, but once both are created nothing does: they carry
// equal scheduling priorities and the scheduler's partial sort is not stable, so their relative order
// becomes a function of whatever else happens to be scheduled in the same frame.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestCreationDependencyEqualPriorityCreationOrder)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedSubObjectOrderObject* ServerParent = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerChild = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	Bridge->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	ReplicationSystem->SetStaticPriority(ServerParent->NetRefHandle, 1.0f);
	ReplicationSystem->SetStaticPriority(ServerChild->NetRefHandle, 1.0f);

	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	Server->UpdateAndSend({Client});

	UReplicatedSubObjectOrderObject* ClientParent = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientChild = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle));

	UE_NET_ASSERT_NE(ClientParent, nullptr);
	UE_NET_ASSERT_NE(ClientChild, nullptr);

	// The creation dependency must place the parent first, even with equal priorities.
	UE_NET_ASSERT_LT(ClientParent->LastRepOrderCounter, ClientChild->LastRepOrderCounter);
}

// Same pair, but other unrelated objects are dirty in the same frame. The creation dependency's ordering
// must not depend on how many other objects are competing for the packet.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestCreationDependencyEqualPriorityCreationOrderWithUnrelatedObjects)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedSubObjectOrderObject* ServerParent = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerChild = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	Bridge->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	ReplicationSystem->SetStaticPriority(ServerParent->NetRefHandle, 1.0f);
	ReplicationSystem->SetStaticPriority(ServerChild->NetRefHandle, 1.0f);

	// Unrelated objects sharing the same priority, replicating in the same frame as the pair.
	TArray<UReplicatedSubObjectOrderObject*> Unrelated;
	for (int32 It = 0; It < 4; ++It)
	{
		UReplicatedSubObjectOrderObject* Object = Server->CreateObject<UReplicatedSubObjectOrderObject>();
		ReplicationSystem->SetStaticPriority(Object->NetRefHandle, 1.0f);
		Unrelated.Add(Object);
	}

	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	Server->UpdateAndSend({Client});

	UReplicatedSubObjectOrderObject* ClientParent = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientChild = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle));

	UE_NET_ASSERT_NE(ClientParent, nullptr);
	UE_NET_ASSERT_NE(ClientChild, nullptr);

	UE_NET_ASSERT_LT(ClientParent->LastRepOrderCounter, ClientChild->LastRepOrderCounter);
}

// Internal index carries no relation to a creation dependency, so a child created before its parent - and therefore
// holding the lower index - must still be applied after it. Guards against ordering the pair by index.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestCreationDependencyInitialStateOrderWhenChildHasLowerRepIndex)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	FReplicationSystemTestClient* Client = CreateClient();

	// Child first, so it gets the lower internal index.
	UReplicatedSubObjectOrderObject* ServerChild = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerParent = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	Bridge->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);

	ReplicationSystem->SetStaticPriority(ServerParent->NetRefHandle, 1.0f);
	ReplicationSystem->SetStaticPriority(ServerChild->NetRefHandle, 1.0f);

	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	Server->UpdateAndSend({Client});

	UReplicatedSubObjectOrderObject* ClientParent = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientChild = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle));

	UE_NET_ASSERT_NE(ClientParent, nullptr);
	UE_NET_ASSERT_NE(ClientChild, nullptr);

	UE_NET_ASSERT_LT(ClientParent->LastRepOrderCounter, ClientChild->LastRepOrderCounter);
}

// A chain and a fan-in, all created in one frame with equal priorities and declared in an order that does not match the
// dependencies. Every object must still be applied after all of the objects its creation dependencies name.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestCreationDependencyInitialStateOrdersChainAndMultipleParents)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	FReplicationSystemTestClient* Client = CreateClient();

	// Created in reverse dependency order so read order cannot accidentally satisfy the constraints.
	UReplicatedSubObjectOrderObject* ServerGrandChild = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerChild = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerSecondParent = Server->CreateObject<UReplicatedSubObjectOrderObject>();
	UReplicatedSubObjectOrderObject* ServerParent = Server->CreateObject<UReplicatedSubObjectOrderObject>();

	// Chain: Parent -> Child -> GrandChild. Fan-in: GrandChild also depends on SecondParent.
	Bridge->AddCreationDependencyLink(ServerParent->NetRefHandle, ServerChild->NetRefHandle);
	Bridge->AddCreationDependencyLink(ServerChild->NetRefHandle, ServerGrandChild->NetRefHandle);
	Bridge->AddCreationDependencyLink(ServerSecondParent->NetRefHandle, ServerGrandChild->NetRefHandle);

	for (UReplicatedSubObjectOrderObject* Object : { ServerParent, ServerSecondParent, ServerChild, ServerGrandChild })
	{
		ReplicationSystem->SetStaticPriority(Object->NetRefHandle, 1.0f);
	}

	UReplicatedSubObjectOrderObject::RepOrderCounter = 0U;

	Server->UpdateAndSend({Client});

	UReplicatedSubObjectOrderObject* ClientParent = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerParent->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientSecondParent = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerSecondParent->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientChild = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerChild->NetRefHandle));
	UReplicatedSubObjectOrderObject* ClientGrandChild = Cast<UReplicatedSubObjectOrderObject>(Client->GetReplicationBridge()->GetReplicatedObject(ServerGrandChild->NetRefHandle));

	UE_NET_ASSERT_NE(ClientParent, nullptr);
	UE_NET_ASSERT_NE(ClientSecondParent, nullptr);
	UE_NET_ASSERT_NE(ClientChild, nullptr);
	UE_NET_ASSERT_NE(ClientGrandChild, nullptr);

	UE_NET_ASSERT_LT(ClientParent->LastRepOrderCounter, ClientChild->LastRepOrderCounter);
	UE_NET_ASSERT_LT(ClientChild->LastRepOrderCounter, ClientGrandChild->LastRepOrderCounter);
	UE_NET_ASSERT_LT(ClientSecondParent->LastRepOrderCounter, ClientGrandChild->LastRepOrderCounter);
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestBasicCreationDependencyFiltering)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should now exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Filter out parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should not exist on client
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyRemoveLink)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should now exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Filter out parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should not exist on client
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Remove dependency link
	Bridge->RemoveCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Child should come back into scope.
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Filter in parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, InvalidNetObjectFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Parent should come back into scope.
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyTwoParentsRemoveOneLink)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* FilteredParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);
	Bridge->AddCreationDependencyLink(FilteredParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should now exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(FilteredParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Filter out parent
	ReplicationSystem->SetFilter(FilteredParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Parent should exist, FilteredParent and Child should not.
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(FilteredParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Remove dependency link
	Bridge->RemoveCreationDependencyLink(FilteredParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Child should come back into scope.
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(FilteredParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyParentDestroyed)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should now exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Filter out parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both should be filtered
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Destroy parent
	Server->DestroyObject(ParentObject);

	// Send and deliver packets
	// TODO: We update and send here twice because the base implementation of creation dependency handling
	//       doesn't bring the child back into scope until two updates have passed. The second update can be
	//       removed here once we've set bCVarRepFilterUpdateCreationDependenciesOnRelevancyChange=true by default
	//       or once we've fixed the base implementation to filter in the child object immediately.
	Server->UpdateAndSend({ Client });
	Server->UpdateAndSend({ Client });

	// Child should come back into scope.
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestNestedCreationDependencyFiltering)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn root object
	UReplicatedTestObject* RootObject = Server->CreateObject();
	TArray<UReplicatedTestObject*> Objects;
	Objects.Add(RootObject);

	// Spawn chain of dependent objects
	constexpr uint32 NumObjects = 16;
	for (uint32 ObjectIndex = 1U; ObjectIndex < NumObjects; ++ObjectIndex)
	{
		UReplicatedTestObject* ChildObject = Server->CreateObject();
		Bridge->AddCreationDependencyLink(Objects.Last()->NetRefHandle, ChildObject->NetRefHandle);
		Objects.Add(ChildObject);
	}

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should all exist on client
	for (UReplicatedTestObject* Object : Objects)
	{
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Object->NetRefHandle));
	}

	// Filter out root object
	ReplicationSystem->SetFilter(Objects[0]->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should not exist on client
	for (UReplicatedTestObject* Object : Objects)
	{
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Object->NetRefHandle));
	}
}

// Tests creation dependencies with multiple parents, multiple children, and parents created first.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestComplexCreationDependencyFiltering)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// There are 3 layers of objects in this creation dependency graph.
	// 1st layer is TopObjects[4]. They don't depend on anything.
	// 2nd layer is MiddleObjects[4]. MiddleObjects[i] depends on TopObjects[i] and TopObjects[i+1] if it exists.
	// 3rd layer is BottomObjects[4]. BottomObjects[i] depends on MiddleObjects[i] and MiddleObjects[i+1] if it exists.

	// Create parents first, then children
	constexpr uint32 ArrayObjectCount = 4;

	// Create TopObjects[4]
	UReplicatedTestObject* TopObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : TopObjects)
	{
		Object = Server->CreateObject();
	}

	// Create MiddleObjects[4]
	UReplicatedTestObject* MiddleObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : MiddleObjects)
	{
		Object = Server->CreateObject();
	}

	// Create BottomObjects[4]
	UReplicatedTestObject* BottomObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : BottomObjects)
	{
		Object = Server->CreateObject();
	}

	// Add creation dependency links
	for (uint32 ObjectIndex = 0; ObjectIndex < ArrayObjectCount - 1; ++ObjectIndex)
	{
		Bridge->AddCreationDependencyLink(TopObjects[ObjectIndex]->NetRefHandle, MiddleObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(TopObjects[ObjectIndex + 1]->NetRefHandle, MiddleObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(MiddleObjects[ObjectIndex]->NetRefHandle, BottomObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(MiddleObjects[ObjectIndex + 1]->NetRefHandle, BottomObjects[ObjectIndex]->NetRefHandle);
	}
	Bridge->AddCreationDependencyLink(TopObjects[ArrayObjectCount - 1]->NetRefHandle, MiddleObjects[ArrayObjectCount - 1]->NetRefHandle);
	Bridge->AddCreationDependencyLink(MiddleObjects[ArrayObjectCount - 1]->NetRefHandle, BottomObjects[ArrayObjectCount - 1]->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should all exist on client
	for (uint32 ObjectIndex = 0; ObjectIndex < ArrayObjectCount; ++ObjectIndex)
	{
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[ObjectIndex]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[ObjectIndex]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[ObjectIndex]->NetRefHandle));
	}

	{
		// Filter out MiddleObjects[1]
		ReplicationSystem->SetFilter(MiddleObjects[1]->NetRefHandle, NotRoutedFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects should all exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-1] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter out TopObjects[2]
		ReplicationSystem->SetFilter(TopObjects[2]->NetRefHandle, NotRoutedFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects[2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1-2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-2] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter in MiddleObjects[1]
		// Nothing should change because one of its parents is filtered out
		ReplicationSystem->SetFilter(MiddleObjects[1]->NetRefHandle, InvalidNetObjectFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects[2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1-2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-2] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter in TopObjects[2]
		ReplicationSystem->SetFilter(TopObjects[2]->NetRefHandle, InvalidNetObjectFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// Objects should all exist on client
		for (uint32 ObjectIndex = 0U; ObjectIndex < ArrayObjectCount; ++ObjectIndex)
		{
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[ObjectIndex]->NetRefHandle));
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[ObjectIndex]->NetRefHandle));
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[ObjectIndex]->NetRefHandle));
		}
	}
}

// Tests creation dependencies with multiple parents, multiple children, and children created first.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestComplexCreationDependencyFilteringReversed)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// There are 3 layers of objects in this creation dependency graph.
	// 1st layer is TopObjects[4]. They don't depend on anything.
	// 2nd layer is MiddleObjects[4]. MiddleObjects[i] depends on TopObjects[i] and TopObjects[i+1] if it exists.
	// 3rd layer is BottomObjects[4]. BottomObjects[i] depends on MiddleObjects[i] and MiddleObjects[i+1] if it exists.

	// Create children first, then parents
	constexpr uint32 ArrayObjectCount = 4;

	// Create BottomObjects[4]
	UReplicatedTestObject* BottomObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : BottomObjects)
	{
		Object = Server->CreateObject();
	}

	// Create MiddleObjects[4]
	UReplicatedTestObject* MiddleObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : MiddleObjects)
	{
		Object = Server->CreateObject();
	}

	// Create TopObjects[4]
	UReplicatedTestObject* TopObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : TopObjects)
	{
		Object = Server->CreateObject();
	}

	// Add creation dependency links
	for (uint32 ObjectIndex = 0U; ObjectIndex < ArrayObjectCount - 1; ++ObjectIndex)
	{
		Bridge->AddCreationDependencyLink(TopObjects[ObjectIndex]->NetRefHandle, MiddleObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(TopObjects[ObjectIndex + 1]->NetRefHandle, MiddleObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(MiddleObjects[ObjectIndex]->NetRefHandle, BottomObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(MiddleObjects[ObjectIndex + 1]->NetRefHandle, BottomObjects[ObjectIndex]->NetRefHandle);
	}
	Bridge->AddCreationDependencyLink(TopObjects[ArrayObjectCount - 1]->NetRefHandle, MiddleObjects[ArrayObjectCount - 1]->NetRefHandle);
	Bridge->AddCreationDependencyLink(MiddleObjects[ArrayObjectCount - 1]->NetRefHandle, BottomObjects[ArrayObjectCount - 1]->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should all exist on client
	for (uint32 ObjectIndex = 0U; ObjectIndex < ArrayObjectCount; ++ObjectIndex)
	{
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[ObjectIndex]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[ObjectIndex]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[ObjectIndex]->NetRefHandle));
	}

	{
		// Filter out MiddleObjects[1]
		ReplicationSystem->SetFilter(MiddleObjects[1]->NetRefHandle, NotRoutedFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects should all exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-1] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter out TopObjects[2]
		ReplicationSystem->SetFilter(TopObjects[2]->NetRefHandle, NotRoutedFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects[2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1-2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-2] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter in MiddleObjects[1]
		// Nothing should change because one of its parents is filtered out
		ReplicationSystem->SetFilter(MiddleObjects[1]->NetRefHandle, InvalidNetObjectFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects[2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1-2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-2] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter in TopObjects[2]
		ReplicationSystem->SetFilter(TopObjects[2]->NetRefHandle, InvalidNetObjectFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// Objects should all exist on client
		for (uint32 ObjectIndex = 0U; ObjectIndex < ArrayObjectCount; ++ObjectIndex)
		{
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[ObjectIndex]->NetRefHandle));
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[ObjectIndex]->NetRefHandle));
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[ObjectIndex]->NetRefHandle));
		}
	}
}

// Tests creation dependencies with multiple parents, multiple children, and mixed parent/child object creation order.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestComplexCreationDependencyFilteringMixedOrder)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// There are 3 layers of objects in this creation dependency graph.
	// 1st layer is TopObjects[4]. They don't depend on anything.
	// 2nd layer is MiddleObjects[4]. MiddleObjects[i] depends on TopObjects[i] and TopObjects[i+1] if it exists.
	// 3rd layer is BottomObjects[4]. BottomObjects[i] depends on MiddleObjects[i] and MiddleObjects[i+1] if it exists.

	// Create MiddleObjects first to simulate creating some children before their parents and some parents before their children
	constexpr uint32 ArrayObjectCount = 4;

	// Create MiddleObjects[4]
	UReplicatedTestObject* MiddleObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : MiddleObjects)
	{
		Object = Server->CreateObject();
	}

	// Create TopObjects[4]
	UReplicatedTestObject* TopObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : TopObjects)
	{
		Object = Server->CreateObject();
	}

	// Create BottomObjects[4]
	UReplicatedTestObject* BottomObjects[ArrayObjectCount];
	for (UReplicatedTestObject*& Object : BottomObjects)
	{
		Object = Server->CreateObject();
	}

	// Add creation dependency links
	for (uint32 ObjectIndex = 0; ObjectIndex < ArrayObjectCount - 1; ++ObjectIndex)
	{
		Bridge->AddCreationDependencyLink(TopObjects[ObjectIndex]->NetRefHandle, MiddleObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(TopObjects[ObjectIndex + 1]->NetRefHandle, MiddleObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(MiddleObjects[ObjectIndex]->NetRefHandle, BottomObjects[ObjectIndex]->NetRefHandle);
		Bridge->AddCreationDependencyLink(MiddleObjects[ObjectIndex + 1]->NetRefHandle, BottomObjects[ObjectIndex]->NetRefHandle);
	}
	Bridge->AddCreationDependencyLink(TopObjects[ArrayObjectCount - 1]->NetRefHandle, MiddleObjects[ArrayObjectCount - 1]->NetRefHandle);
	Bridge->AddCreationDependencyLink(MiddleObjects[ArrayObjectCount - 1]->NetRefHandle, BottomObjects[ArrayObjectCount - 1]->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Objects should all exist on client
	for (uint32 ObjectIndex = 0U; ObjectIndex < ArrayObjectCount; ++ObjectIndex)
	{
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[ObjectIndex]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[ObjectIndex]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[ObjectIndex]->NetRefHandle));
	}

	{
		// Filter out MiddleObjects[1]
		ReplicationSystem->SetFilter(MiddleObjects[1]->NetRefHandle, NotRoutedFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects should all exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-1] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter out TopObjects[2]
		ReplicationSystem->SetFilter(TopObjects[2]->NetRefHandle, NotRoutedFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects[2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1-2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-2] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter in MiddleObjects[1]
		// Nothing should change because one of its parents is filtered out
		ReplicationSystem->SetFilter(MiddleObjects[1]->NetRefHandle, InvalidNetObjectFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// TopObjects[2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[0]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(TopObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[3]->NetRefHandle));

		// MiddleObjects[1-2] should not exist on the client
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(MiddleObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[3]->NetRefHandle));

		// BottomObjects[0-2] should not exist on the client
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[0]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[1]->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(BottomObjects[2]->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[3]->NetRefHandle));
	}

	{
		// Filter in TopObjects[2]
		ReplicationSystem->SetFilter(TopObjects[2]->NetRefHandle, InvalidNetObjectFilterHandle);

		// Send and deliver packets
		Server->UpdateAndSend({ Client });

		// Objects should all exist on client
		for (uint32 ObjectIndex = 0U; ObjectIndex < ArrayObjectCount; ++ObjectIndex)
		{
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(TopObjects[ObjectIndex]->NetRefHandle));
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(MiddleObjects[ObjectIndex]->NetRefHandle));
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(BottomObjects[ObjectIndex]->NetRefHandle));
		}
	}
}

// Add a creation dependency link after the parent has already been filtered out.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyAddedAfterParentFilteredOut)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();

	// Filter out the parent before adding the creation dependency
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Parent should not exist, child should exist (no dependency yet)
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Add the creation dependency while the parent is filtered out
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both should be gone since the parent is filtered out and the child depends on it
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Filter parent back in
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, InvalidNetObjectFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should now exist on the client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
}

// Filter a creation dependency parent out via an exclusion group filter
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyFilteredByExclusionGroup)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Add parent to an exclusion group and filter it out
	FNetObjectGroupHandle ExclusionGroup = ReplicationSystem->CreateGroup(NAME_None);
	ReplicationSystem->AddExclusionFilterGroup(ExclusionGroup);
	ReplicationSystem->AddToGroup(ExclusionGroup, ParentObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should be filtered out
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Filter the parent back in
	ReplicationSystem->SetGroupFilterStatus(ExclusionGroup, ENetFilterStatus::Allow);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should exist on client again
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
}

// Filter a creation dependency parent out via an owner filter
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyFilteredByOwnerFilter)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Set owner filter on parent without setting an owning connection, which filters it out for all connections
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, ToOwnerFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should be filtered out
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Set the client as the owning connection to filter the parent back in
	ReplicationSystem->SetOwningNetConnection(ParentObject->NetRefHandle, Client->ConnectionIdOnServer);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should exist on client again
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
}

// Filter a creation dependency out via dynamic filter, then filter in with an inclusion group.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyFilteredByDynamicFilterOverriddenByInclusionGroup)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Filter out parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should be filtered out
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));

	// Add parent to an inclusion group and allow it for this connection, overriding the dynamic filter
	FNetObjectGroupHandle InclusionGroup = ReplicationSystem->CreateGroup(NAME_None);
	ReplicationSystem->AddInclusionFilterGroup(InclusionGroup);
	ReplicationSystem->AddToGroup(InclusionGroup, ParentObject->NetRefHandle);
	ReplicationSystem->SetGroupFilterStatus(InclusionGroup, Client->ConnectionIdOnServer, ENetFilterStatus::Allow);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Both objects should exist on client again since the inclusion group overrides the dynamic filter
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
}

// Add a replicated subobject to a child in a creation dependency, filter out the parent, then filter it back in.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyChildSubObjectFilteredWithParent)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects and set up creation dependency
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Add a replicated subobject to the child
	UReplicatedTestObject* ChildSubObject = Server->CreateSubObject(ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects should exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));

	// Filter out the parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Parent, child, and the child's subobject should all be filtered out
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));

	// Add a replicated subobject to the child AFTER parent is filtered
	UReplicatedTestObject* ChildSubObjectAddedAfterFilterApplied = Server->CreateSubObject(ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects should be filtered, including the child subobject added after the parent was filtered.
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObjectAddedAfterFilterApplied->NetRefHandle));

	// Filter the parent back in
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, InvalidNetObjectFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects should exist on client again
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildSubObjectAddedAfterFilterApplied->NetRefHandle));
}

// Destroy a subobject filtered by creation dependency, add a new object and verify stale state doesn't filter it out
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyChildSubObjectDeleted)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects and set up creation dependency
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Add a replicated subobject to the child
	UReplicatedTestObject* ChildSubObject = Server->CreateSubObject(ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects should exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));

	// Filter out the parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Parent, child, and the child's subobject should all be filtered out
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));

	// Destroy child subobject
	const FNetRefHandle ChildSubObjectHandle = ChildSubObject->NetRefHandle;
	Server->DestroyObject(ChildSubObject);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Parent, child, and the child's subobject should all not exist on the client
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObjectHandle));

	// Filter the parent back in
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, InvalidNetObjectFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects except the destroyed subobject should exist on client again
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObjectHandle));

	// Create another object, should reuse internal index of destroyed subobject
	UReplicatedTestObject* ObjectReusingInternalIndex = Server->CreateObject();

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects should exist on the client (old creation dependency state from the destroyed subobject shouldn't filter out the new object)
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ObjectReusingInternalIndex->NetRefHandle));
}

// Destroy a child + subobject filtered by creation dependency, add two new objects and verify stale state doesn't filter them out
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencyChildAndSubObjectDeleted)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects and set up creation dependency
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);

	// Add a replicated subobject to the child
	UReplicatedTestObject* ChildSubObject = Server->CreateSubObject(ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects should exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));

	// Filter out the parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Parent, child, and the child's subobject should all be filtered out
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));

	// Destroy child object and subobject.
	const FNetRefHandle ChildObjectHandle = ChildObject->NetRefHandle;
	const FNetRefHandle ChildSubObjectHandle = ChildSubObject->NetRefHandle;
	Server->DestroyObject(ChildObject);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Parent, child, and the child's subobject should all not exist on the client
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObjectHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObjectHandle));

	// Filter the parent back in
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, InvalidNetObjectFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Only the parent object should exist.
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObjectHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObjectHandle));

	// Create two objects, should reuse internal index of the destroyed child + subobject
	UReplicatedTestObject* ObjectReusingChildInternalIndex = Server->CreateObject();
	UReplicatedTestObject* ObjectReusingChildSubObjectInternalIndex = Server->CreateObject();	

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects should exist on the client (old creation dependency state from the destroyed objects shouldn't filter out the new objects)
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ObjectReusingChildInternalIndex->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ObjectReusingChildSubObjectInternalIndex->NetRefHandle));
}

// Detach a subobject from a creation-dependency-filtered child in the same frame the child's dependency link is removed.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCreationDependencySubObjectDetachedAfterLinkRemoved)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
	FNetRefHandleManager& NetRefHandleManager = ReplicationSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Spawn server objects, set up a creation dependency and add a subobject to the child
	UReplicatedTestObject* ParentObject = Server->CreateObject();
	UReplicatedTestObject* ChildObject = Server->CreateObject();
	Bridge->AddCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);
	UReplicatedTestObject* ChildSubObject = Server->CreateSubObject(ChildObject->NetRefHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// All objects should exist on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));

	// Filter out the parent
	ReplicationSystem->SetFilter(ParentObject->NetRefHandle, NotRoutedFilterHandle);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// The child and its subobject should be filtered out through the creation dependency
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObject->NetRefHandle));

	// Remove the dependency link first so the child has no creation dependencies when the subobject is detached, then
	// detach and destroy the subobject before the next update runs.
	const FNetRefHandle ChildSubObjectHandle = ChildSubObject->NetRefHandle;
	Bridge->RemoveCreationDependencyLink(ParentObject->NetRefHandle, ChildObject->NetRefHandle);
	NetRefHandleManager.RemoveSubObject(ChildSubObjectHandle);
	Server->DestroyObject(ChildSubObject);

	// Send and deliver packets
	Server->UpdateAndSend({ Client });
	Server->UpdateAndSend({ Client });

	// The child should come back into scope now that the link to the filtered out parent is gone
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ParentObject->NetRefHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ChildObject->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ChildSubObjectHandle));

	// Create another object, should reuse the internal index of the destroyed subobject
	UReplicatedTestObject* ObjectReusingInternalIndex = Server->CreateObject();

	// Send and deliver packets
	Server->UpdateAndSend({ Client });

	// Stale creation dependency filter state from the destroyed subobject shouldn't filter out the new object
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ObjectReusingInternalIndex->NetRefHandle));
}

UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, TestCircularDependencyIsDenied)
{
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Spawn at least two objects on the server
	constexpr uint32 ObjectCount = 4;
	UTestReplicatedIrisObject* ServerObjects[ObjectCount];
	for (UTestReplicatedIrisObject*& ServerObject : ServerObjects)
	{
		ServerObject = Server->CreateObject();
	}

	// Add all dependencies but the one creating the circular dependency
	for (uint32 ObjectIt = 0, ObjectEndIt = ObjectCount - 1; ObjectIt < ObjectEndIt; ++ObjectIt)
	{
		Bridge->AddDependentObject(ServerObjects[ObjectIt]->NetRefHandle, ServerObjects[ObjectIt + 1]->NetRefHandle);
	}

	// Create circular dependency
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		FTestEnsureScope SuppressEnsureScope;
		Bridge->AddDependentObject(ServerObjects[ObjectCount - 1]->NetRefHandle, ServerObjects[0]->NetRefHandle);
	}

	// Verify the circular dependency wasn't created
	const FNetRefHandleManager& NetRefHandleManager = Server->ReplicationSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();
	UE_NET_ASSERT_TRUE(NetRefHandleManager.GetDependentObjectParents(NetRefHandleManager.GetInternalIndex(ServerObjects[0]->NetRefHandle)).IsEmpty());
}

// Create a dependency chain with three objects. Mark dependent objects as not routed. All three objects should replicate.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, DependentObjectIsInScopeIfParentChainIsInScope)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Objects are created in arbitrary order
	{
		UTestReplicatedIrisObject* ServerRootObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerParentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject();

		ReplicationSystem->SetFilter(ServerParentObject->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(ServerDependentObject->NetRefHandle, NotRoutedFilterHandle);

		Bridge->AddDependentObject(ServerRootObject->NetRefHandle, ServerParentObject->NetRefHandle);
		Bridge->AddDependentObject(ServerParentObject->NetRefHandle, ServerDependentObject->NetRefHandle);

		Server->UpdateAndSend({ Client });

		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerRootObject->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerParentObject->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerDependentObject->NetRefHandle));

		// Cleanup a bit
		Server->DestroyObject(ServerDependentObject);
		Server->DestroyObject(ServerParentObject);
		Server->DestroyObject(ServerRootObject);

		Server->UpdateAndSend({ Client });
	}

	// Objects are created in reverse order to the previous test
	{
		UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerParentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerRootObject = Server->CreateObject();

		ReplicationSystem->SetFilter(ServerParentObject->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(ServerDependentObject->NetRefHandle, NotRoutedFilterHandle);

		Bridge->AddDependentObject(ServerRootObject->NetRefHandle, ServerParentObject->NetRefHandle);
		Bridge->AddDependentObject(ServerParentObject->NetRefHandle, ServerDependentObject->NetRefHandle);

		Server->UpdateAndSend({ Client });

		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerRootObject->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerParentObject->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerDependentObject->NetRefHandle));

		// Cleanup a bit
		Server->DestroyObject(ServerDependentObject);
		Server->DestroyObject(ServerParentObject);
		Server->DestroyObject(ServerRootObject);

		Server->UpdateAndSend({ Client });
	}
}

// Create a dependency chain with three objects. Mark dependent objects as not routed. Exclusion filter out middle object. Only the root object should replicate.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, DependentObjectIsNotInScopeIfParentIsNotInScope)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Objects are created in arbitrary order
	{
		UTestReplicatedIrisObject* ServerRootObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerParentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject();

		ReplicationSystem->SetFilter(ServerParentObject->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(ServerDependentObject->NetRefHandle, NotRoutedFilterHandle);

		Bridge->AddDependentObject(ServerRootObject->NetRefHandle, ServerParentObject->NetRefHandle);
		Bridge->AddDependentObject(ServerParentObject->NetRefHandle, ServerDependentObject->NetRefHandle);

		FNetObjectGroupHandle ExclusionGroup = ReplicationSystem->CreateGroup(NAME_None);
		ReplicationSystem->AddToGroup(ExclusionGroup, ServerParentObject->NetRefHandle);
		ReplicationSystem->AddExclusionFilterGroup(ExclusionGroup);

		Server->UpdateAndSend({ Client });

		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerRootObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParentObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerDependentObject->NetRefHandle));

		// Cleanup a bit
		ReplicationSystem->DestroyGroup(ExclusionGroup);

		Server->DestroyObject(ServerDependentObject);
		Server->DestroyObject(ServerParentObject);
		Server->DestroyObject(ServerRootObject);

		Server->UpdateAndSend({ Client });
	}

	// Objects are created in reverse order to the previous test
	{
		UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerParentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerRootObject = Server->CreateObject();

		ReplicationSystem->SetFilter(ServerParentObject->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(ServerDependentObject->NetRefHandle, NotRoutedFilterHandle);

		Bridge->AddDependentObject(ServerRootObject->NetRefHandle, ServerParentObject->NetRefHandle);
		Bridge->AddDependentObject(ServerParentObject->NetRefHandle, ServerDependentObject->NetRefHandle);

		FNetObjectGroupHandle ExclusionGroup = ReplicationSystem->CreateGroup(NAME_None);
		ReplicationSystem->AddToGroup(ExclusionGroup, ServerParentObject->NetRefHandle);
		ReplicationSystem->AddExclusionFilterGroup(ExclusionGroup);

		Server->UpdateAndSend({ Client });

		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerRootObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParentObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerDependentObject->NetRefHandle));

		// Cleanup a bit
		ReplicationSystem->DestroyGroup(ExclusionGroup);

		Server->DestroyObject(ServerDependentObject);
		Server->DestroyObject(ServerParentObject);
		Server->DestroyObject(ServerRootObject);

		Server->UpdateAndSend({ Client });
	}
}

// Create a dependency chain with three objects. Mark all objects as not routed. No objects should replicate.
UE_NET_TEST_FIXTURE(FTestFilteredDependentObjectFixture, DependentObjectIsNotInScopeIfRootIsDynamicallyFilteredOut)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Objects are created in arbitrary order
	{
		UTestReplicatedIrisObject* ServerRootObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerParentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject();

		ReplicationSystem->SetFilter(ServerRootObject->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(ServerParentObject->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(ServerDependentObject->NetRefHandle, NotRoutedFilterHandle);

		Bridge->AddDependentObject(ServerRootObject->NetRefHandle, ServerParentObject->NetRefHandle);
		Bridge->AddDependentObject(ServerParentObject->NetRefHandle, ServerDependentObject->NetRefHandle);

		Server->UpdateAndSend({ Client });

		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerRootObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParentObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerDependentObject->NetRefHandle));

		// Cleanup a bit
		Server->DestroyObject(ServerDependentObject);
		Server->DestroyObject(ServerParentObject);
		Server->DestroyObject(ServerRootObject);

		Server->UpdateAndSend({ Client });
	}

	// Objects are created in reverse order to the previous test
	{
		UTestReplicatedIrisObject* ServerDependentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerParentObject = Server->CreateObject();
		UTestReplicatedIrisObject* ServerRootObject = Server->CreateObject();

		ReplicationSystem->SetFilter(ServerRootObject->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(ServerParentObject->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(ServerDependentObject->NetRefHandle, NotRoutedFilterHandle);

		Bridge->AddDependentObject(ServerRootObject->NetRefHandle, ServerParentObject->NetRefHandle);
		Bridge->AddDependentObject(ServerParentObject->NetRefHandle, ServerDependentObject->NetRefHandle);

		Server->UpdateAndSend({ Client });

		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerRootObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerParentObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ServerDependentObject->NetRefHandle));

		// Cleanup a bit
		Server->DestroyObject(ServerDependentObject);
		Server->DestroyObject(ServerParentObject);
		Server->DestroyObject(ServerRootObject);

		Server->UpdateAndSend({ Client });
	}
}

// Runs the tests of derived fixtures with object scope hysteresis enabled or disabled.
class FTestDependentObjectHysteresisModeFixture : public FTestFilteredDependentObjectFixture
{
protected:
	// Hysteresis frame count of every filtered object, in both modes. Only the enabled mode applies it.
	static constexpr uint8 FixtureHysteresisFrameCount = 3;

	virtual bool IsObjectScopeHysteresisEnabled() const = 0;

	virtual void SetUp() override
	{
		ObjectScopeHysteresis.Set(IsObjectScopeHysteresisEnabled());
		FixtureDefaultHysteresisFrameCount.Set(FixtureHysteresisFrameCount);
		FixtureHysteresisUpdateConnectionThrottling.Set(1);
		FTestFilteredDependentObjectFixture::SetUp();
	}

	virtual void TearDown() override
	{
		FTestFilteredDependentObjectFixture::TearDown();
		FixtureHysteresisUpdateConnectionThrottling.Restore();
		FixtureDefaultHysteresisFrameCount.Restore();
		ObjectScopeHysteresis.Restore();
	}

	// Number of frames a dynamically filtered out object stays in scope after it is filtered out.
	uint32 GetHysteresisFrameCount() const
	{
		return IsObjectScopeHysteresisEnabled() ? FixtureHysteresisFrameCount : 0U;
	}

	// Updates and sends until the objects that leave scope this frame and HysteresisLevelCount levels of dynamically filtered dependent objects below them are filtered out.
	void UpdateAndSendPastHysteresis(const TArrayView<FReplicationSystemTestClient*const>& ClientsToUpdate, uint32 HysteresisLevelCount = 1)
	{
		for (uint32 FrameIt = 0, FrameCount = 1U + HysteresisLevelCount*GetHysteresisFrameCount(); FrameIt < FrameCount; ++FrameIt)
		{
			Server->UpdateAndSend(ClientsToUpdate);
		}
	}

	// Creates the objects in slot order and returns whether their internal indices follow it, so tests control which dependent objects are evaluated before their parents.
	template<uint32 ObjectCount>
	bool CreateObjectsInIndexOrder(FNetRefHandle (&OutHandles)[ObjectCount])
	{
		const FNetRefHandleManager& NetRefHandleManager = Server->ReplicationSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();

		FInternalNetRefIndex PreviousObjectIndex = InvalidInternalNetRefIndex;
		for (FNetRefHandle& Handle : OutHandles)
		{
			Handle = Server->CreateObject()->NetRefHandle;
			const FInternalNetRefIndex ObjectIndex = NetRefHandleManager.GetInternalIndex(Handle);
			if (ObjectIndex <= PreviousObjectIndex)
			{
				return false;
			}
			PreviousObjectIndex = ObjectIndex;
		}

		return true;
	}

	FNetObjectGroupHandle CreateExclusionGroup(FNetRefHandle Handle, ENetFilterStatus FilterStatus)
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		const FNetObjectGroupHandle Group = ReplicationSystem->CreateGroup(NAME_None);
		ReplicationSystem->AddToGroup(Group, Handle);
		ReplicationSystem->AddExclusionFilterGroup(Group);
		ReplicationSystem->SetGroupFilterStatus(Group, FilterStatus);
		return Group;
	}

private:
	TScopedCDOProperty<UReplicationFilteringConfig, bool> ObjectScopeHysteresis{FName("bEnableObjectScopeHysteresis")};
	TScopedCDOProperty<UReplicationFilteringConfig, uint8> FixtureDefaultHysteresisFrameCount{FName("DefaultHysteresisFrameCount")};
	TScopedCDOProperty<UReplicationFilteringConfig, uint8> FixtureHysteresisUpdateConnectionThrottling{FName("HysteresisUpdateConnectionThrottling")};
};

// A dynamically filtered out dependent object with one parent of each kind: excluded by a group filter, dynamically filtered out without parents of its own, and a dependent object in scope only through its own root parent.
// Each creation order gives the parents a different mix of internal indices lower and higher than the dependent object's.
class FTestDependentObjectWithMixedParentsFixture : public FTestDependentObjectHysteresisModeFixture
{
protected:
	enum class EObjectRole : uint8
	{
		Dependent,
		ExcludedParent,
		NotRoutedParent,
		DependentParent,
		Root,
		Count
	};

	static constexpr EObjectRole ParentsAfterDependent[] = { EObjectRole::Dependent, EObjectRole::ExcludedParent, EObjectRole::NotRoutedParent, EObjectRole::DependentParent, EObjectRole::Root };
	static constexpr EObjectRole ParentsBeforeDependent[] = { EObjectRole::Root, EObjectRole::DependentParent, EObjectRole::NotRoutedParent, EObjectRole::ExcludedParent, EObjectRole::Dependent };
	static constexpr EObjectRole DependentParentBeforeDependentRootAfter[] = { EObjectRole::ExcludedParent, EObjectRole::DependentParent, EObjectRole::Dependent, EObjectRole::NotRoutedParent, EObjectRole::Root };
	static constexpr EObjectRole DependentParentAfterDependentRootBefore[] = { EObjectRole::Root, EObjectRole::NotRoutedParent, EObjectRole::Dependent, EObjectRole::ExcludedParent, EObjectRole::DependentParent };

	void TestDependentObjectWithMixedParents(TConstArrayView<EObjectRole> CreationOrder)
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		const FNetRefHandleManager& NetRefHandleManager = ReplicationSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();

		FReplicationSystemTestClient* TestClients[] = { CreateClient(), CreateClient() };

		UE_NET_ASSERT_EQ(CreationOrder.Num(), int32(EObjectRole::Count));
		UTestReplicatedIrisObject* Objects[uint32(EObjectRole::Count)] = {};
		FInternalNetRefIndex PreviousObjectIndex = InvalidInternalNetRefIndex;
		for (const EObjectRole Role : CreationOrder)
		{
			UTestReplicatedIrisObject* Object = Server->CreateObject();
			const FInternalNetRefIndex ObjectIndex = NetRefHandleManager.GetInternalIndex(Object->NetRefHandle);
			UE_NET_ASSERT_LT_MSG(PreviousObjectIndex, ObjectIndex, "Internal indices must follow the creation order");
			PreviousObjectIndex = ObjectIndex;
			Objects[uint32(Role)] = Object;
		}

		const FNetRefHandle Dependent = Objects[uint32(EObjectRole::Dependent)]->NetRefHandle;
		const FNetRefHandle ExcludedParent = Objects[uint32(EObjectRole::ExcludedParent)]->NetRefHandle;
		const FNetRefHandle NotRoutedParent = Objects[uint32(EObjectRole::NotRoutedParent)]->NetRefHandle;
		const FNetRefHandle DependentParent = Objects[uint32(EObjectRole::DependentParent)]->NetRefHandle;
		const FNetRefHandle Root = Objects[uint32(EObjectRole::Root)]->NetRefHandle;

		ReplicationSystem->SetFilter(Dependent, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(NotRoutedParent, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(DependentParent, NotRoutedFilterHandle);

		Bridge->AddDependentObject(Root, DependentParent);
		Bridge->AddDependentObject(ExcludedParent, Dependent);
		Bridge->AddDependentObject(DependentParent, Dependent);
		Bridge->AddDependentObject(NotRoutedParent, Dependent);

		const FNetObjectGroupHandle ExcludedParentGroup = ReplicationSystem->CreateGroup(NAME_None);
		ReplicationSystem->AddToGroup(ExcludedParentGroup, ExcludedParent);
		ReplicationSystem->AddExclusionFilterGroup(ExcludedParentGroup);
		ReplicationSystem->SetGroupFilterStatus(ExcludedParentGroup, ENetFilterStatus::Disallow);

		const FNetObjectGroupHandle RootGroup = ReplicationSystem->CreateGroup(NAME_None);
		ReplicationSystem->AddToGroup(RootGroup, Root);
		ReplicationSystem->AddExclusionFilterGroup(RootGroup);
		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);

		Server->UpdateAndSend({ TestClients[0], TestClients[1] });
		for (FReplicationSystemTestClient* Client : TestClients)
		{
			UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(ExcludedParent));
			UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(NotRoutedParent));
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentParent));
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent), "Dependent object must replicate through its dependent parent");
		}

		const FNetObjectGroupHandle DependentGroup = ReplicationSystem->CreateGroup(NAME_None);
		ReplicationSystem->AddToGroup(DependentGroup, Dependent);
		ReplicationSystem->AddExclusionFilterGroup(DependentGroup);
		ReplicationSystem->SetGroupFilterStatus(DependentGroup, ENetFilterStatus::Disallow);
		Server->UpdateAndSend({ TestClients[0], TestClients[1] });
		for (FReplicationSystemTestClient* Client : TestClients)
		{
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentParent));
			UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Dependent), "Parents must not override the dependent object's own exclusion");
		}

		ReplicationSystem->SetGroupFilterStatus(DependentGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ TestClients[0], TestClients[1] });
		for (FReplicationSystemTestClient* Client : TestClients)
		{
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent), "Dependent object must replicate through its dependent parent");
		}

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ TestClients[0], TestClients[1] }, 2);
		for (FReplicationSystemTestClient* Client : TestClients)
		{
			UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentParent));
			UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Dependent), "No parent allows the dependent object to replicate");
		}

		ReplicationSystem->SetGroupFilterStatus(ExcludedParentGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ TestClients[0], TestClients[1] });
		for (FReplicationSystemTestClient* Client : TestClients)
		{
			UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentParent));
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent), "Dependent object must replicate through its no longer excluded parent");
		}

		ReplicationSystem->SetGroupFilterStatus(ExcludedParentGroup, ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ TestClients[0], TestClients[1] });
		for (FReplicationSystemTestClient* Client : TestClients)
		{
			UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Dependent), "No parent allows the dependent object to replicate");
		}

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ TestClients[0], TestClients[1] });
		for (FReplicationSystemTestClient* Client : TestClients)
		{
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentParent));
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent), "Dependent object must replicate through its dependent parent");
			UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(NotRoutedParent));
		}
	}
};

class FTestDependentObjectWithMixedParentsWithHysteresisFixture : public FTestDependentObjectWithMixedParentsFixture
{
protected:
	virtual bool IsObjectScopeHysteresisEnabled() const override { return true; }
};

class FTestDependentObjectWithMixedParentsWithoutHysteresisFixture : public FTestDependentObjectWithMixedParentsFixture
{
protected:
	virtual bool IsObjectScopeHysteresisEnabled() const override { return false; }
};

UE_NET_TEST_FIXTURE(FTestDependentObjectWithMixedParentsWithHysteresisFixture, ParentsAfterDependent) { TestDependentObjectWithMixedParents(ParentsAfterDependent); }
UE_NET_TEST_FIXTURE(FTestDependentObjectWithMixedParentsWithoutHysteresisFixture, ParentsAfterDependent) { TestDependentObjectWithMixedParents(ParentsAfterDependent); }

UE_NET_TEST_FIXTURE(FTestDependentObjectWithMixedParentsWithHysteresisFixture, ParentsBeforeDependent) { TestDependentObjectWithMixedParents(ParentsBeforeDependent); }
UE_NET_TEST_FIXTURE(FTestDependentObjectWithMixedParentsWithoutHysteresisFixture, ParentsBeforeDependent) { TestDependentObjectWithMixedParents(ParentsBeforeDependent); }

UE_NET_TEST_FIXTURE(FTestDependentObjectWithMixedParentsWithHysteresisFixture, DependentParentBeforeDependentRootAfter) { TestDependentObjectWithMixedParents(DependentParentBeforeDependentRootAfter); }
UE_NET_TEST_FIXTURE(FTestDependentObjectWithMixedParentsWithoutHysteresisFixture, DependentParentBeforeDependentRootAfter) { TestDependentObjectWithMixedParents(DependentParentBeforeDependentRootAfter); }

UE_NET_TEST_FIXTURE(FTestDependentObjectWithMixedParentsWithHysteresisFixture, DependentParentAfterDependentRootBefore) { TestDependentObjectWithMixedParents(DependentParentAfterDependentRootBefore); }
UE_NET_TEST_FIXTURE(FTestDependentObjectWithMixedParentsWithoutHysteresisFixture, DependentParentAfterDependentRootBefore) { TestDependentObjectWithMixedParents(DependentParentAfterDependentRootBefore); }

// Dynamically filtered out dependent objects created before their dependent parents, so a dependent object's parents are never in scope yet when it is evaluated and its scope is only resolved by walking up to the root.
class FTestDependentObjectChainFixture : public FTestDependentObjectHysteresisModeFixture
{
protected:
	void TestDependentObjectChain()
	{
		enum EObject : uint32 { Dependent, DependentParent, DependentGrandparent, Root, Count };

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		FNetRefHandle Handles[Count];
		UE_NET_ASSERT_TRUE_MSG(CreateObjectsInIndexOrder(Handles), "Internal indices must follow the creation order");

		for (const EObject DependentObject : { Dependent, DependentParent, DependentGrandparent })
		{
			ReplicationSystem->SetFilter(Handles[DependentObject], NotRoutedFilterHandle);
		}

		Bridge->AddDependentObject(Handles[Root], Handles[DependentGrandparent]);
		Bridge->AddDependentObject(Handles[DependentGrandparent], Handles[DependentParent]);
		Bridge->AddDependentObject(Handles[DependentParent], Handles[Dependent]);

		const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Handles[Root], ENetFilterStatus::Allow);

		Server->UpdateAndSend({ Client });
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Handle), "The whole chain must replicate through the root");
		}

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ Client }, 3);
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Handle), "No object of the chain may replicate once the root is excluded");
		}

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Handle), "The whole chain must replicate through the root");
		}
	}

	void TestDependentObjectDiamond()
	{
		enum EObject : uint32 { Dependent, LeftParent, RightParent, SharedGrandparent, Root, Count };

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		FNetRefHandle Handles[Count];
		UE_NET_ASSERT_TRUE_MSG(CreateObjectsInIndexOrder(Handles), "Internal indices must follow the creation order");

		for (const EObject DependentObject : { Dependent, LeftParent, RightParent, SharedGrandparent })
		{
			ReplicationSystem->SetFilter(Handles[DependentObject], NotRoutedFilterHandle);
		}

		Bridge->AddDependentObject(Handles[Root], Handles[SharedGrandparent]);
		Bridge->AddDependentObject(Handles[SharedGrandparent], Handles[LeftParent]);
		Bridge->AddDependentObject(Handles[SharedGrandparent], Handles[RightParent]);
		Bridge->AddDependentObject(Handles[LeftParent], Handles[Dependent]);
		Bridge->AddDependentObject(Handles[RightParent], Handles[Dependent]);

		const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Handles[Root], ENetFilterStatus::Allow);

		Server->UpdateAndSend({ Client });
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Handle), "The whole diamond must replicate through the root");
		}

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ Client }, 3);
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Handle), "No object of the diamond may replicate once the root is excluded");
		}

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Handle), "The whole diamond must replicate through the root");
		}
	}

	void TestDependentParentInHysteresisKeepsDependentInScope(bool bDependentHasLowestIndex)
	{
		enum EObject : uint32 { Root, DependentParent, Dependent, Count };

		const uint32 HysteresisFrameCount = GetHysteresisFrameCount();
		UE_NET_ASSERT_GT(HysteresisFrameCount, 0U);

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		FNetRefHandle HandlesInIndexOrder[Count];
		UE_NET_ASSERT_TRUE_MSG(CreateObjectsInIndexOrder(HandlesInIndexOrder), "Internal indices must follow the creation order");

		FNetRefHandle Handles[Count];
		for (uint32 ObjectIt = 0; ObjectIt < Count; ++ObjectIt)
		{
			Handles[ObjectIt] = HandlesInIndexOrder[bDependentHasLowestIndex ? Count - 1U - ObjectIt : ObjectIt];
		}

		ReplicationSystem->SetFilter(Handles[DependentParent], NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(Handles[Dependent], NotRoutedFilterHandle);

		Bridge->AddDependentObject(Handles[Root], Handles[DependentParent]);
		Bridge->AddDependentObject(Handles[DependentParent], Handles[Dependent]);

		const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Handles[Root], ENetFilterStatus::Allow);

		Server->UpdateAndSend({ Client });
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Handle));
		}

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
		for (uint32 FrameIt = 0; FrameIt < HysteresisFrameCount; ++FrameIt)
		{
			Server->UpdateAndSend({ Client });
			UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Handles[Root]));
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Handles[DependentParent]), "Dependent parent must be kept in scope by hysteresis");
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Handles[Dependent]), "Dependent object must stay in scope through its dependent parent in hysteresis");
		}

		uint32 DependentParentFilteredOutFrame = 0;
		uint32 DependentFilteredOutFrame = 0;
		for (uint32 FrameIt = HysteresisFrameCount + 1; FrameIt <= 3U*HysteresisFrameCount && DependentFilteredOutFrame == 0; ++FrameIt)
		{
			Server->UpdateAndSend({ Client });
			if (DependentParentFilteredOutFrame == 0 && !Client->IsResolvableNetRefHandle(Handles[DependentParent]))
			{
				DependentParentFilteredOutFrame = FrameIt;
			}
			if (!Client->IsResolvableNetRefHandle(Handles[Dependent]))
			{
				DependentFilteredOutFrame = FrameIt;
			}
		}

		UE_NET_ASSERT_EQ_MSG(DependentParentFilteredOutFrame, HysteresisFrameCount + 1U, "Dependent parent must be filtered out once its hysteresis times out");
		UE_NET_ASSERT_EQ_MSG(DependentFilteredOutFrame, 2U*HysteresisFrameCount + 1U, "Dependent object must start its own hysteresis once its dependent parent is filtered out");
	}

	void TestFormerDependentObjectIsFilteredOutWhenParentIsDestroyed()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Parent = Server->CreateObject();
		UReplicatedTestObject* Dependent = Server->CreateObject();
		ReplicationSystem->SetFilter(Dependent->NetRefHandle, NotRoutedFilterHandle);
		Bridge->AddDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object must replicate through its parent");

		Server->DestroyObject(Parent);
		Server->UpdateAndSend({ Client });
		UpdateAndSendPastHysteresis({ Client });
		UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "An object no longer dependent on any parent must be filtered by its own filter");
	}

	void TestDependentObjectFollowsItsOwnDynamicFilter()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Parent = Server->CreateObject();
		UReplicatedTestObject* Dependent = Server->CreateObject();
		SetMockFilterStatus(ENetFilterStatus::Allow);
		ReplicationSystem->SetFilter(Dependent->NetRefHandle, MockFilterHandle);
		Bridge->AddDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);
		const FNetObjectGroupHandle ParentGroup = CreateExclusionGroup(Parent->NetRefHandle, ENetFilterStatus::Disallow);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Parent->NetRefHandle));
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object allowed by its own filter must replicate");

		SetMockFilterStatus(ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ Client });
		UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object filtered out by its own filter must not replicate without a parent in scope");

		ReplicationSystem->SetGroupFilterStatus(ParentGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object must replicate through its parent");

		ReplicationSystem->SetGroupFilterStatus(ParentGroup, ENetFilterStatus::Disallow);
		SetMockFilterStatus(ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object allowed by its own filter must replicate");
	}

	void TestLateJoiningClientReceivesDependentObjects()
	{
		enum EObject : uint32 { Dependent, DependentParent, Root, Count };

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* EarlyClient = CreateClient();

		FNetRefHandle Handles[Count];
		UE_NET_ASSERT_TRUE_MSG(CreateObjectsInIndexOrder(Handles), "Internal indices must follow the creation order");

		ReplicationSystem->SetFilter(Handles[Dependent], NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(Handles[DependentParent], NotRoutedFilterHandle);
		Bridge->AddDependentObject(Handles[Root], Handles[DependentParent]);
		Bridge->AddDependentObject(Handles[DependentParent], Handles[Dependent]);

		for (uint32 FrameIt = 0; FrameIt < 4; ++FrameIt)
		{
			Server->UpdateAndSend({ EarlyClient });
		}

		FReplicationSystemTestClient* LateClient = CreateClient();
		Server->UpdateAndSend({ EarlyClient, LateClient });
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE_MSG(EarlyClient->IsResolvableNetRefHandle(Handle), "The whole chain must replicate through the root");
			UE_NET_ASSERT_TRUE_MSG(LateClient->IsResolvableNetRefHandle(Handle), "The whole chain must replicate through the root to a late joining client");
		}
	}

	void TestDependentObjectsFollowParentScopePerConnection()
	{
		enum EObject : uint32 { Dependent, DependentParent, Root, Count };

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* IncludedClient = CreateClient();
		FReplicationSystemTestClient* ExcludedClient = CreateClient();

		FNetRefHandle Handles[Count];
		UE_NET_ASSERT_TRUE_MSG(CreateObjectsInIndexOrder(Handles), "Internal indices must follow the creation order");

		ReplicationSystem->SetFilter(Handles[Dependent], NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(Handles[DependentParent], NotRoutedFilterHandle);
		Bridge->AddDependentObject(Handles[Root], Handles[DependentParent]);
		Bridge->AddDependentObject(Handles[DependentParent], Handles[Dependent]);

		const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Handles[Root], ENetFilterStatus::Allow);

		Server->UpdateAndSend({ IncludedClient, ExcludedClient });

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ExcludedClient->ConnectionIdOnServer, ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ IncludedClient, ExcludedClient }, 2);
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE_MSG(IncludedClient->IsResolvableNetRefHandle(Handle), "The whole chain must replicate to the connection the root is in scope for");
			UE_NET_ASSERT_FALSE_MSG(ExcludedClient->IsResolvableNetRefHandle(Handle), "No object of the chain may replicate to the connection the root is excluded for");
		}

		ReplicationSystem->SetGroupFilterStatus(RootGroup, ExcludedClient->ConnectionIdOnServer, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ IncludedClient, ExcludedClient });
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE_MSG(ExcludedClient->IsResolvableNetRefHandle(Handle), "The whole chain must replicate once the root is no longer excluded");
		}
	}

	void TestCreationDependentsFollowDependentParent()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Root = Server->CreateObject();
		UReplicatedTestObject* DependentParent = Server->CreateObject();
		UReplicatedTestObject* CreationDependent = Server->CreateObject();
		UReplicatedTestObject* DependentOfCreationDependent = Server->CreateObject();
		ReplicationSystem->SetFilter(DependentParent->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(DependentOfCreationDependent->NetRefHandle, NotRoutedFilterHandle);
		Bridge->AddDependentObject(Root->NetRefHandle, DependentParent->NetRefHandle);
		Bridge->AddCreationDependencyLink(DependentParent->NetRefHandle, CreationDependent->NetRefHandle);
		Bridge->AddDependentObject(CreationDependent->NetRefHandle, DependentOfCreationDependent->NetRefHandle);
		const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Root->NetRefHandle, ENetFilterStatus::Disallow);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle));
		UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle), "Creation dependent must not replicate before the object it depends on");
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle));

		for (uint32 It = 0; It < 2; ++It)
		{
			ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);
			Server->UpdateAndSend({ Client });
			UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle));
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle), "Creation dependent must replicate in the same frame as the dependent object it depends on");
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle), "Dependent object must follow its parent when it is filtered in by creation dependency");

			ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
			for (uint32 FrameIt = 0, FrameCount = 1U + 2U*GetHysteresisFrameCount(); FrameIt < FrameCount; ++FrameIt)
			{
				Server->UpdateAndSend({ Client });
				UE_NET_ASSERT_EQ_MSG(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle), Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle), "Creation dependent must leave scope in the same frame as the dependent object it depends on");
			}
			UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle));
			UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle), "Dependent object must follow its parent when it is filtered out by creation dependency");
		}
	}

	// An object that depends on a creation dependent must leave scope when that creation dependent is excluded,
	// even if the creation dependent entered scope during the dependent object pass of an earlier frame.
	void TestDependentOfCreationDependentLeavesScopeWithIt()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Root = Server->CreateObject();
		UReplicatedTestObject* DependentParent = Server->CreateObject();
		UReplicatedTestObject* CreationDependent = Server->CreateObject();
		UReplicatedTestObject* DependentOfCreationDependent = Server->CreateObject();
		ReplicationSystem->SetFilter(DependentParent->NetRefHandle, NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(DependentOfCreationDependent->NetRefHandle, NotRoutedFilterHandle);
		Bridge->AddDependentObject(Root->NetRefHandle, DependentParent->NetRefHandle);
		Bridge->AddCreationDependencyLink(DependentParent->NetRefHandle, CreationDependent->NetRefHandle);
		Bridge->AddDependentObject(CreationDependent->NetRefHandle, DependentOfCreationDependent->NetRefHandle);
		const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Root->NetRefHandle, ENetFilterStatus::Disallow);
		const FNetObjectGroupHandle CreationDependentGroup = CreateExclusionGroup(CreationDependent->NetRefHandle, ENetFilterStatus::Allow);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle));

		// DependentParent, CreationDependent and DependentOfCreationDependent all enter scope while dependent objects are updated.
		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle));

		// CreationDependent is excluded before dependent objects are updated. Its scope now matches the value stored at the start of the previous pass.
		ReplicationSystem->SetGroupFilterStatus(CreationDependentGroup, ENetFilterStatus::Disallow);
		Server->UpdateAndSend({ Client });
		UpdateAndSendPastHysteresis({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle));
		UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle), "Dependent object must leave scope when its only parent is excluded");
	}

	// An object that depends on a creation dependent must come back into scope when that creation dependent does,
	// even if the creation dependent left scope during the dependent object pass of an earlier frame.
	void TestDependentOfCreationDependentReturnsWithIt()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Root = Server->CreateObject();
		UReplicatedTestObject* DependentParent = Server->CreateObject();
		UReplicatedTestObject* CreationDependent = Server->CreateObject();
		UReplicatedTestObject* DependentOfCreationDependent = Server->CreateObject();
		SetMockFilterStatus(ENetFilterStatus::Disallow);
		ReplicationSystem->SetFilter(DependentParent->NetRefHandle, MockFilterHandle);
		ReplicationSystem->SetFilter(DependentOfCreationDependent->NetRefHandle, NotRoutedFilterHandle);
		Bridge->AddDependentObject(Root->NetRefHandle, DependentParent->NetRefHandle);
		Bridge->AddCreationDependencyLink(DependentParent->NetRefHandle, CreationDependent->NetRefHandle);
		Bridge->AddDependentObject(CreationDependent->NetRefHandle, DependentOfCreationDependent->NetRefHandle);
		const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Root->NetRefHandle, ENetFilterStatus::Allow);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle));

		// DependentParent, CreationDependent and DependentOfCreationDependent all leave scope while dependent objects are updated.
		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
		Server->UpdateAndSend({ Client });
		UpdateAndSendPastHysteresis({ Client }, 2);
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle));

		// DependentParent's own filter lets it back in, which filters CreationDependent back in before dependent objects are updated.
		SetMockFilterStatus(ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentParent->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(CreationDependent->NetRefHandle));
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(DependentOfCreationDependent->NetRefHandle), "Dependent object must return to scope with its parent");
	}

	void TestDependentParentLeavingScopeWithoutHysteresisKeepsDependentFilteredOut()
	{
		enum EObject : uint32 { Dependent, DependentParent, Root, Count };

		TArray<FObjectScopeHysteresisProfile> HysteresisProfiles;
		FObjectScopeHysteresisProfile& NoHysteresisProfile = HysteresisProfiles.Emplace_GetRef();
		NoHysteresisProfile.FilterProfileName = FName("NoHysteresis");
		NoHysteresisProfile.HysteresisFrameCount = 0;
		TScopedCDOProperty<UReplicationFilteringConfig, TArray<FObjectScopeHysteresisProfile>> ScopedHysteresisProfiles(FName("HysteresisProfiles"), HysteresisProfiles);

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		FNetRefHandle Handles[Count];
		UE_NET_ASSERT_TRUE_MSG(CreateObjectsInIndexOrder(Handles), "Internal indices must follow the creation order");

		ReplicationSystem->SetFilter(Handles[Dependent], NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(Handles[DependentParent], NotRoutedFilterHandle, FName("NoHysteresis"));
		Bridge->AddDependentObject(Handles[Root], Handles[DependentParent]);
		Bridge->AddDependentObject(Handles[DependentParent], Handles[Dependent]);

		const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Handles[Root], ENetFilterStatus::Allow);
		const FNetObjectGroupHandle DependentGroup = CreateExclusionGroup(Handles[Dependent], ENetFilterStatus::Disallow);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Handles[DependentParent]));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Handles[Dependent]));

		ReplicationSystem->SetGroupFilterStatus(DependentGroup, ENetFilterStatus::Allow);
		ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Handles[DependentParent]));
		UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Handles[Dependent]), "Dependent object must not start hysteresis from the status its parent had before it left scope");
	}

	void TestDependentObjectRemovedFromParentInScope()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		SetMockFilterStatus(ENetFilterStatus::Disallow);
		UReplicatedTestObject* FilteredOutParent = Server->CreateObject();
		ReplicationSystem->SetFilter(FilteredOutParent->NetRefHandle, MockFilterHandle);
		UReplicatedTestObject* Parent = Server->CreateObject();
		UReplicatedTestObject* Dependent = Server->CreateObject();
		ReplicationSystem->SetFilter(Dependent->NetRefHandle, NotRoutedFilterHandle);
		Bridge->AddDependentObject(FilteredOutParent->NetRefHandle, Dependent->NetRefHandle);
		Bridge->AddDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(FilteredOutParent->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		Bridge->RemoveDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);
		UpdateAndSendPastHysteresis({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Parent->NetRefHandle));
		UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object must leave scope once its only parent in scope is removed");

		SetMockFilterStatus(ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object must replicate through its remaining parent");
	}

	void TestDependentObjectFilteredOutByItsOwnFilterStaysInScopeThroughParent()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Parent = Server->CreateObject();
		UReplicatedTestObject* Dependent = Server->CreateObject();
		SetMockFilterStatus(ENetFilterStatus::Allow);
		ReplicationSystem->SetFilter(Dependent->NetRefHandle, MockFilterHandle);
		Bridge->AddDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);
		const FNetObjectGroupHandle ParentGroup = CreateExclusionGroup(Parent->NetRefHandle, ENetFilterStatus::Allow);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		SetMockFilterStatus(ENetFilterStatus::Disallow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object filtered out by its own filter must replicate through its parent");

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		ReplicationSystem->SetGroupFilterStatus(ParentGroup, ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));
	}

	void TestSubObjectAddedToFilteredOutDependentObject()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Parent = Server->CreateObject();
		UReplicatedTestObject* Dependent = Server->CreateObject();
		ReplicationSystem->SetFilter(Dependent->NetRefHandle, NotRoutedFilterHandle);
		Bridge->AddDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);
		const FNetObjectGroupHandle ParentGroup = CreateExclusionGroup(Parent->NetRefHandle, ENetFilterStatus::Disallow);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		UReplicatedTestObject* SubObject = Server->CreateSubObject(Dependent->NetRefHandle);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(SubObject->NetRefHandle), "Subobject must follow its filtered out root");

		ReplicationSystem->SetGroupFilterStatus(ParentGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(SubObject->NetRefHandle));

		UReplicatedTestObject* LateSubObject = Server->CreateSubObject(Dependent->NetRefHandle);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(LateSubObject->NetRefHandle), "Subobject added to a dependent object in scope must replicate");

		ReplicationSystem->SetGroupFilterStatus(ParentGroup, ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(SubObject->NetRefHandle));
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(LateSubObject->NetRefHandle));
	}

	void TestDependentObjectGainingAndLosingCreationDependency()
	{
		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Parent = Server->CreateObject();
		UReplicatedTestObject* CreationParent = Server->CreateObject();
		UReplicatedTestObject* Dependent = Server->CreateObject();
		ReplicationSystem->SetFilter(Dependent->NetRefHandle, NotRoutedFilterHandle);
		Bridge->AddDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);

		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		Bridge->AddCreationDependencyLink(CreationParent->NetRefHandle, Dependent->NetRefHandle);
		UpdateAndSendPastHysteresis({ Client });
		UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "An object with creation dependencies must not replicate through the objects it depends on");

		Bridge->RemoveCreationDependencyLink(CreationParent->NetRefHandle, Dependent->NetRefHandle);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object must replicate through its parent again once it loses its creation dependency");
	}

	void TestReusedConnectionReceivesDependentObjects()
	{
		enum EObject : uint32 { Dependent, DependentParent, Root, Count };

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* RemovedClient = CreateClient();

		FNetRefHandle Handles[Count];
		UE_NET_ASSERT_TRUE_MSG(CreateObjectsInIndexOrder(Handles), "Internal indices must follow the creation order");

		ReplicationSystem->SetFilter(Handles[Dependent], NotRoutedFilterHandle);
		ReplicationSystem->SetFilter(Handles[DependentParent], NotRoutedFilterHandle);
		Bridge->AddDependentObject(Handles[Root], Handles[DependentParent]);
		Bridge->AddDependentObject(Handles[DependentParent], Handles[Dependent]);

		Server->UpdateAndSend({ RemovedClient });
		const uint32 RemovedConnectionId = RemovedClient->ConnectionIdOnServer;
		DestroyClient(RemovedClient);

		FReplicationSystemTestClient* Client = CreateClient();
		UE_NET_ASSERT_EQ_MSG(Client->ConnectionIdOnServer, RemovedConnectionId, "The new connection must reuse the id of the removed one");
		Server->UpdateAndSend({ Client });
		for (const FNetRefHandle Handle : Handles)
		{
			UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Handle), "The whole chain must replicate to a connection reusing the id of a removed one");
		}
	}

	void TestTogglingUpdateDependentObjectsOnRelevancyChange()
	{
		IConsoleVariable* UpdateOnRelevancyChangeCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Net.Iris.Filtering.UpdateDependentObjectsOnRelevancyChange"));
		UE_NET_ASSERT_NE(UpdateOnRelevancyChangeCVar, nullptr);
		const bool bOriginalValue = UpdateOnRelevancyChangeCVar->GetBool();
		ON_SCOPE_EXIT
		{
			UpdateOnRelevancyChangeCVar->Set(bOriginalValue, ECVF_SetByCode);
		};

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
		FReplicationSystemTestClient* Client = CreateClient();

		UReplicatedTestObject* Parent = Server->CreateObject();
		UReplicatedTestObject* Dependent = Server->CreateObject();
		ReplicationSystem->SetFilter(Dependent->NetRefHandle, NotRoutedFilterHandle);
		Bridge->AddDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);
		const FNetObjectGroupHandle ParentGroup = CreateExclusionGroup(Parent->NetRefHandle, ENetFilterStatus::Allow);

		UpdateOnRelevancyChangeCVar->Set(false, ECVF_SetByCode);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		UpdateOnRelevancyChangeCVar->Set(true, ECVF_SetByCode);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		ReplicationSystem->SetGroupFilterStatus(ParentGroup, ENetFilterStatus::Disallow);
		UpdateAndSendPastHysteresis({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		UpdateOnRelevancyChangeCVar->Set(false, ECVF_SetByCode);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		ReplicationSystem->SetGroupFilterStatus(ParentGroup, ENetFilterStatus::Allow);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

		UpdateOnRelevancyChangeCVar->Set(true, ECVF_SetByCode);
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));
	}

	// Randomly changes the scope of objects and the dependencies between them, and compares each connection's scope with one computed from scratch.
	void TestRandomScopeAndDependencyChanges(bool bUpdateDependentObjectsOnRelevancyChange)
	{
		IConsoleVariable* UpdateOnRelevancyChangeCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Net.Iris.Filtering.UpdateDependentObjectsOnRelevancyChange"));
		UE_NET_ASSERT_NE(UpdateOnRelevancyChangeCVar, nullptr);
		const bool bOriginalValue = UpdateOnRelevancyChangeCVar->GetBool();
		ON_SCOPE_EXIT
		{
			UpdateOnRelevancyChangeCVar->Set(bOriginalValue, ECVF_SetByCode);
		};
		UpdateOnRelevancyChangeCVar->Set(bUpdateDependentObjectsOnRelevancyChange, ECVF_SetByCode);

		constexpr int32 ClientCount = 3;
		constexpr int32 ObjectCount = 20;
		constexpr int32 RootObjectCount = 6;
		constexpr int32 FrameCount = 300;

		UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
		UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

		TArray<FReplicationSystemTestClient*> TestClients;
		for (int32 ClientIt = 0; ClientIt < ClientCount; ++ClientIt)
		{
			TestClients.Add(CreateClient());
		}

		struct FTestObject
		{
			UReplicatedTestObject* ServerObject = nullptr;
			FNetObjectGroupHandle ExclusionGroup;
			FNetObjectGroupHandle InclusionGroup;
			uint32 ExcludedClientsMask = 0;
			uint32 IncludedClientsMask = 0;
			// Parents always have a lower index in the test object array, which prevents dependency cycles.
			TArray<int32> Parents;
		};

		FRandomStream Random(0x1D6E5);

		// Shuffled so internal indices don't follow the dependency order.
		TArray<UReplicatedTestObject*> ServerObjects;
		for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
		{
			ServerObjects.Add(Server->CreateObject());
		}
		for (int32 ObjectIt = ObjectCount - 1; ObjectIt > 0; --ObjectIt)
		{
			ServerObjects.Swap(ObjectIt, Random.RandRange(0, ObjectIt));
		}

		TArray<FTestObject> Objects;
		Objects.SetNum(ObjectCount);
		for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
		{
			FTestObject& Object = Objects[ObjectIt];
			Object.ServerObject = ServerObjects[ObjectIt];
			ReplicationSystem->SetFilter(Object.ServerObject->NetRefHandle, NotRoutedFilterHandle);
			Object.ExclusionGroup = CreateExclusionGroup(Object.ServerObject->NetRefHandle, ENetFilterStatus::Allow);

			Object.InclusionGroup = ReplicationSystem->CreateGroup(NAME_None);
			ReplicationSystem->AddToGroup(Object.InclusionGroup, Object.ServerObject->NetRefHandle);
			ReplicationSystem->AddInclusionFilterGroup(Object.InclusionGroup);

			if (ObjectIt >= RootObjectCount)
			{
				const int32 ParentIt = Random.RandRange(0, ObjectIt - 1);
				Object.Parents.Add(ParentIt);
				Bridge->AddDependentObject(Objects[ParentIt].ServerObject->NetRefHandle, Object.ServerObject->NetRefHandle);
			}
		}

		const FReplicationFiltering& Filtering = ReplicationSystem->GetReplicationSystemInternal()->GetFiltering();
		const FNetRefHandleManager& NetRefHandleManager = ReplicationSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();

		struct FScopeComparison
		{
			int32 MissingObjectIt = INDEX_NONE;
			int32 MissingClientIt = INDEX_NONE;
			int32 ExtraObjectCount = 0;
		};

		auto CompareScopes = [&]()
		{
			FScopeComparison Comparison;
			for (int32 ClientIt = 0; ClientIt < ClientCount; ++ClientIt)
			{
				const uint32 ClientMask = 1U << ClientIt;
				const FNetBitArrayView ObjectsInScope = Filtering.GetRelevantObjectsInScope(TestClients[ClientIt]->ConnectionIdOnServer);

				TArray<bool, TInlineAllocator<ObjectCount>> ExpectedInScope;
				for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
				{
					const FTestObject& Object = Objects[ObjectIt];
					bool bIsAllowed = (Object.IncludedClientsMask & ClientMask) != 0;
					for (const int32 ParentIt : Object.Parents)
					{
						bIsAllowed |= ExpectedInScope[ParentIt];
					}

					const bool bIsExpectedInScope = bIsAllowed && (Object.ExcludedClientsMask & ClientMask) == 0;
					ExpectedInScope.Add(bIsExpectedInScope);

					const bool bIsInScope = ObjectsInScope.GetBit(NetRefHandleManager.GetInternalIndex(Object.ServerObject->NetRefHandle));
					if (bIsExpectedInScope && !bIsInScope && Comparison.MissingObjectIt == INDEX_NONE)
					{
						Comparison.MissingObjectIt = ObjectIt;
						Comparison.MissingClientIt = ClientIt;
					}
					else if (!bIsExpectedInScope && bIsInScope)
					{
						++Comparison.ExtraObjectCount;
					}
				}
			}

			return Comparison;
		};

		// Hysteresis only delays objects leaving scope, so the scope must contain the expected one and match it once every hysteresis timed out.
		const uint32 HysteresisFrameCount = GetHysteresisFrameCount();
		constexpr int32 SettleInterval = 25;
		int32 FramesWithObjectsInHysteresis = 0;

		for (int32 FrameIt = 0; FrameIt < FrameCount; ++FrameIt)
		{
			for (int32 ChangeIt = 0, ChangeCount = Random.RandRange(1, 4); ChangeIt < ChangeCount; ++ChangeIt)
			{
				const int32 ObjectIt = Random.RandRange(0, ObjectCount - 1);
				FTestObject& Object = Objects[ObjectIt];
				const int32 ClientIt = Random.RandRange(0, ClientCount - 1);
				const uint32 ClientMask = 1U << ClientIt;
				const uint32 ConnectionId = TestClients[ClientIt]->ConnectionIdOnServer;

				switch (Random.RandRange(0, 3))
				{
					case 0:
					{
						Object.ExcludedClientsMask ^= ClientMask;
						ReplicationSystem->SetGroupFilterStatus(Object.ExclusionGroup, ConnectionId, (Object.ExcludedClientsMask & ClientMask) ? ENetFilterStatus::Disallow : ENetFilterStatus::Allow);
						break;
					}

					case 1:
					{
						Object.IncludedClientsMask ^= ClientMask;
						ReplicationSystem->SetGroupFilterStatus(Object.InclusionGroup, ConnectionId, (Object.IncludedClientsMask & ClientMask) ? ENetFilterStatus::Allow : ENetFilterStatus::Disallow);
						break;
					}

					case 2:
					{
						const int32 ParentIt = ObjectIt > 0 ? Random.RandRange(0, ObjectIt - 1) : INDEX_NONE;
						if (ParentIt != INDEX_NONE && !Object.Parents.Contains(ParentIt))
						{
							Object.Parents.Add(ParentIt);
							Bridge->AddDependentObject(Objects[ParentIt].ServerObject->NetRefHandle, Object.ServerObject->NetRefHandle);
						}
						break;
					}

					default:
					{
						if (!Object.Parents.IsEmpty())
						{
							const int32 ParentIt = Object.Parents[Random.RandRange(0, Object.Parents.Num() - 1)];
							Object.Parents.Remove(ParentIt);
							Bridge->RemoveDependentObject(Objects[ParentIt].ServerObject->NetRefHandle, Object.ServerObject->NetRefHandle);
						}
						break;
					}
				}
			}

			Server->UpdateAndSend(TestClients);

			FScopeComparison Comparison = CompareScopes();
			UE_NET_ASSERT_EQ_MSG(Comparison.MissingObjectIt, INDEX_NONE, "Frame " << FrameIt << ", client " << Comparison.MissingClientIt << ": object expected in scope is filtered out");
			if (HysteresisFrameCount == 0)
			{
				UE_NET_ASSERT_EQ_MSG(Comparison.ExtraObjectCount, 0, "Frame " << FrameIt << ": objects expected to be filtered out are in scope");
			}
			else
			{
				FramesWithObjectsInHysteresis += Comparison.ExtraObjectCount > 0 ? 1 : 0;
				if (FrameIt % SettleInterval == SettleInterval - 1)
				{
					// Each level of dependent objects starts its own hysteresis once its parents leave scope.
					for (uint32 SettleIt = 0, SettleCount = (ObjectCount + 1)*HysteresisFrameCount; SettleIt < SettleCount && Comparison.ExtraObjectCount > 0; ++SettleIt)
					{
						Server->UpdateAndSend(TestClients);
						Comparison = CompareScopes();
						UE_NET_ASSERT_EQ_MSG(Comparison.MissingObjectIt, INDEX_NONE, "Frame " << FrameIt << ", settle frame " << SettleIt << ", client " << Comparison.MissingClientIt << ": object expected in scope is filtered out");
					}
					UE_NET_ASSERT_EQ_MSG(Comparison.ExtraObjectCount, 0, "Frame " << FrameIt << ": objects are still in scope after every hysteresis timed out");
				}
			}
		}

		if (HysteresisFrameCount > 0)
		{
			UE_NET_ASSERT_GT_MSG(FramesWithObjectsInHysteresis, 0, "Hysteresis must keep objects in scope after they are filtered out");
		}
	}
};

class FTestDependentObjectChainWithHysteresisFixture : public FTestDependentObjectChainFixture
{
protected:
	virtual bool IsObjectScopeHysteresisEnabled() const override { return true; }
};

class FTestDependentObjectChainWithoutHysteresisFixture : public FTestDependentObjectChainFixture
{
protected:
	virtual bool IsObjectScopeHysteresisEnabled() const override { return false; }
};

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, ChainIsInScopeOnlyThroughRoot) { TestDependentObjectChain(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, ChainIsInScopeOnlyThroughRoot) { TestDependentObjectChain(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DiamondIsInScopeOnlyThroughRoot) { TestDependentObjectDiamond(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, DiamondIsInScopeOnlyThroughRoot) { TestDependentObjectDiamond(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentParentInHysteresisKeepsDependentInScope) { TestDependentParentInHysteresisKeepsDependentInScope(false); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentParentInHysteresisKeepsDependentWithLowerIndexInScope) { TestDependentParentInHysteresisKeepsDependentInScope(true); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, FormerDependentObjectIsFilteredOutWhenParentIsDestroyed) { TestFormerDependentObjectIsFilteredOutWhenParentIsDestroyed(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, FormerDependentObjectIsFilteredOutWhenParentIsDestroyed) { TestFormerDependentObjectIsFilteredOutWhenParentIsDestroyed(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentObjectFollowsItsOwnDynamicFilter) { TestDependentObjectFollowsItsOwnDynamicFilter(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, DependentObjectFollowsItsOwnDynamicFilter) { TestDependentObjectFollowsItsOwnDynamicFilter(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, LateJoiningClientReceivesDependentObjects) { TestLateJoiningClientReceivesDependentObjects(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, LateJoiningClientReceivesDependentObjects) { TestLateJoiningClientReceivesDependentObjects(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentObjectsFollowParentScopePerConnection) { TestDependentObjectsFollowParentScopePerConnection(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, DependentObjectsFollowParentScopePerConnection) { TestDependentObjectsFollowParentScopePerConnection(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, CreationDependentsFollowDependentParent) { TestCreationDependentsFollowDependentParent(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, CreationDependentsFollowDependentParent) { TestCreationDependentsFollowDependentParent(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentOfCreationDependentLeavesScopeWithIt) { TestDependentOfCreationDependentLeavesScopeWithIt(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, DependentOfCreationDependentLeavesScopeWithIt) { TestDependentOfCreationDependentLeavesScopeWithIt(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentOfCreationDependentReturnsWithIt) { TestDependentOfCreationDependentReturnsWithIt(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, DependentOfCreationDependentReturnsWithIt) { TestDependentOfCreationDependentReturnsWithIt(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentParentLeavingScopeWithoutHysteresisKeepsDependentFilteredOut) { TestDependentParentLeavingScopeWithoutHysteresisKeepsDependentFilteredOut(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentObjectRemovedFromParentInScope) { TestDependentObjectRemovedFromParentInScope(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, DependentObjectRemovedFromParentInScope) { TestDependentObjectRemovedFromParentInScope(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentObjectFilteredOutByItsOwnFilterStaysInScopeThroughParent) { TestDependentObjectFilteredOutByItsOwnFilterStaysInScopeThroughParent(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, DependentObjectFilteredOutByItsOwnFilterStaysInScopeThroughParent) { TestDependentObjectFilteredOutByItsOwnFilterStaysInScopeThroughParent(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, SubObjectAddedToFilteredOutDependentObject) { TestSubObjectAddedToFilteredOutDependentObject(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, SubObjectAddedToFilteredOutDependentObject) { TestSubObjectAddedToFilteredOutDependentObject(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, DependentObjectGainingAndLosingCreationDependency) { TestDependentObjectGainingAndLosingCreationDependency(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, DependentObjectGainingAndLosingCreationDependency) { TestDependentObjectGainingAndLosingCreationDependency(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, ReusedConnectionReceivesDependentObjects) { TestReusedConnectionReceivesDependentObjects(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, ReusedConnectionReceivesDependentObjects) { TestReusedConnectionReceivesDependentObjects(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, TogglingUpdateDependentObjectsOnRelevancyChange) { TestTogglingUpdateDependentObjectsOnRelevancyChange(); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, TogglingUpdateDependentObjectsOnRelevancyChange) { TestTogglingUpdateDependentObjectsOnRelevancyChange(); }

UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, RandomScopeAndDependencyChanges) { TestRandomScopeAndDependencyChanges(true); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, RandomScopeAndDependencyChanges) { TestRandomScopeAndDependencyChanges(true); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithHysteresisFixture, RandomScopeAndDependencyChangesWithoutUpdateOnRelevancyChange) { TestRandomScopeAndDependencyChanges(false); }
UE_NET_TEST_FIXTURE(FTestDependentObjectChainWithoutHysteresisFixture, RandomScopeAndDependencyChangesWithoutUpdateOnRelevancyChange) { TestRandomScopeAndDependencyChanges(false); }

// Dependent object links and creation dependency links form one graph. Links that would close a cycle in it are rejected.
class FTestDependencyCycleFixture : public FTestDependentObjectHysteresisModeFixture
{
protected:
	virtual bool IsObjectScopeHysteresisEnabled() const override { return false; }

	const FNetRefHandleManager& GetNetRefHandleManager() const
	{
		return Server->ReplicationSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();
	}

	bool HasCreationDependency(FNetRefHandle Parent, FNetRefHandle Child) const
	{
		const FNetRefHandleManager& NetRefHandleManager = GetNetRefHandleManager();
		return NetRefHandleManager.GetCreationDependencies(NetRefHandleManager.GetInternalIndex(Child)).Contains(NetRefHandleManager.GetInternalIndex(Parent));
	}

	bool HasDependentObject(FNetRefHandle Parent, FNetRefHandle Dependent) const
	{
		const FNetRefHandleManager& NetRefHandleManager = GetNetRefHandleManager();
		return NetRefHandleManager.GetDependentObjectParents(NetRefHandleManager.GetInternalIndex(Dependent)).Contains(NetRefHandleManager.GetInternalIndex(Parent));
	}
};

// The writer reschedules an object behind its pending creation dependencies, which never terminates on a creation dependency cycle.
UE_NET_TEST_FIXTURE(FTestDependencyCycleFixture, CreationDependencyCycleIsRejected)
{
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObject* A = Server->CreateObject();
	UReplicatedTestObject* B = Server->CreateObject();
	UReplicatedTestObject* C = Server->CreateObject();
	Bridge->AddCreationDependencyLink(A->NetRefHandle, B->NetRefHandle);
	Bridge->AddCreationDependencyLink(B->NetRefHandle, C->NetRefHandle);
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		FTestEnsureScope EnsureScope;
		Bridge->AddCreationDependencyLink(B->NetRefHandle, A->NetRefHandle);
		Bridge->AddCreationDependencyLink(C->NetRefHandle, A->NetRefHandle);
	}

	UE_NET_ASSERT_TRUE(HasCreationDependency(A->NetRefHandle, B->NetRefHandle));
	UE_NET_ASSERT_TRUE(HasCreationDependency(B->NetRefHandle, C->NetRefHandle));
	UE_NET_ASSERT_FALSE_MSG(HasCreationDependency(B->NetRefHandle, A->NetRefHandle), "A direct creation dependency cycle must be rejected");
	UE_NET_ASSERT_FALSE_MSG(HasCreationDependency(C->NetRefHandle, A->NetRefHandle), "An indirect creation dependency cycle must be rejected");

	Server->UpdateAndSend({ Client });
	for (const UReplicatedTestObject* Object : { A, B, C })
	{
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Object->NetRefHandle));
	}
}

// Without the rejected link, the dependent object follows its parent. With it, both objects stayed filtered out forever once the parent had started excluded.
UE_NET_TEST_FIXTURE(FTestDependencyCycleFixture, CreationDependencyOnOwnDependentObjectIsRejected)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObject* Parent = Server->CreateObject();
	UReplicatedTestObject* Dependent = Server->CreateObject();
	ReplicationSystem->SetFilter(Dependent->NetRefHandle, NotRoutedFilterHandle);
	Bridge->AddDependentObject(Parent->NetRefHandle, Dependent->NetRefHandle);
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		FTestEnsureScope EnsureScope;
		Bridge->AddCreationDependencyLink(Dependent->NetRefHandle, Parent->NetRefHandle);
	}
	UE_NET_ASSERT_FALSE(HasCreationDependency(Dependent->NetRefHandle, Parent->NetRefHandle));

	const FNetObjectGroupHandle ParentGroup = CreateExclusionGroup(Parent->NetRefHandle, ENetFilterStatus::Disallow);
	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Parent->NetRefHandle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle));

	ReplicationSystem->SetGroupFilterStatus(ParentGroup, ENetFilterStatus::Allow);
	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Parent->NetRefHandle));
	UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Dependent->NetRefHandle), "Dependent object must replicate through its parent");
}

UE_NET_TEST_FIXTURE(FTestDependencyCycleFixture, DependentObjectOnOwnCreationDependentIsRejected)
{
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObject* CreationParent = Server->CreateObject();
	UReplicatedTestObject* Middle = Server->CreateObject();
	UReplicatedTestObject* CreationChild = Server->CreateObject();
	Bridge->AddCreationDependencyLink(CreationParent->NetRefHandle, Middle->NetRefHandle);
	Bridge->AddDependentObject(Middle->NetRefHandle, CreationChild->NetRefHandle);
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		FTestEnsureScope EnsureScope;
		Bridge->AddDependentObject(CreationChild->NetRefHandle, CreationParent->NetRefHandle);
	}
	UE_NET_ASSERT_FALSE_MSG(HasDependentObject(CreationChild->NetRefHandle, CreationParent->NetRefHandle), "A cycle through a creation dependency must be rejected");

	Server->UpdateAndSend({ Client });
	for (const UReplicatedTestObject* Object : { CreationParent, Middle, CreationChild })
	{
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Object->NetRefHandle));
	}
}

// A creation dependency closing a cycle on a replicating dependent object chain used to filter out the chain for good.
UE_NET_TEST_FIXTURE(FTestDependencyCycleFixture, ClosingCycleOnDependentObjectChainIsRejected)
{
	UReplicationSystem* ReplicationSystem = Server->ReplicationSystem;
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();
	FReplicationSystemTestClient* Client = CreateClient();

	UReplicatedTestObject* Root = Server->CreateObject();
	UReplicatedTestObject* Dependent = Server->CreateObject();
	UReplicatedTestObject* DependentOfDependent = Server->CreateObject();
	ReplicationSystem->SetFilter(Dependent->NetRefHandle, NotRoutedFilterHandle);
	ReplicationSystem->SetFilter(DependentOfDependent->NetRefHandle, NotRoutedFilterHandle);
	Bridge->AddDependentObject(Root->NetRefHandle, Dependent->NetRefHandle);
	Bridge->AddDependentObject(Dependent->NetRefHandle, DependentOfDependent->NetRefHandle);
	const FNetObjectGroupHandle RootGroup = CreateExclusionGroup(Root->NetRefHandle, ENetFilterStatus::Allow);

	Server->UpdateAndSend({ Client });
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		FTestEnsureScope EnsureScope;
		Bridge->AddCreationDependencyLink(DependentOfDependent->NetRefHandle, Dependent->NetRefHandle);
	}
	UE_NET_ASSERT_FALSE(HasCreationDependency(DependentOfDependent->NetRefHandle, Dependent->NetRefHandle));

	for (const ENetFilterStatus RootStatus : { ENetFilterStatus::Allow, ENetFilterStatus::Disallow, ENetFilterStatus::Allow })
	{
		ReplicationSystem->SetGroupFilterStatus(RootGroup, RootStatus);
		Server->UpdateAndSend({ Client });
		const bool bExpectInScope = RootStatus == ENetFilterStatus::Allow;
		for (const UReplicatedTestObject* Object : { Root, Dependent, DependentOfDependent })
		{
			UE_NET_ASSERT_EQ_MSG(Client->IsResolvableNetRefHandle(Object->NetRefHandle), bExpectInScope, "The chain must follow its root");
		}
	}
}

// Each layer is a diamond, so the number of paths from the top doubles per layer. The cycle check must visit each object once.
UE_NET_TEST_FIXTURE(FTestDependencyCycleFixture, CycleCheckIsLinearInDiamondChain)
{
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	constexpr int32 LayerCount = 40;
	UReplicatedTestObject* Top = Server->CreateObject();
	UReplicatedTestObject* Bottom = Top;
	for (int32 LayerIt = 0; LayerIt < LayerCount; ++LayerIt)
	{
		UReplicatedTestObject* Left = Server->CreateObject();
		UReplicatedTestObject* Right = Server->CreateObject();
		UReplicatedTestObject* Join = Server->CreateObject();
		Bridge->AddDependentObject(Bottom->NetRefHandle, Left->NetRefHandle);
		Bridge->AddDependentObject(Bottom->NetRefHandle, Right->NetRefHandle);
		Bridge->AddDependentObject(Left->NetRefHandle, Join->NetRefHandle);
		Bridge->AddDependentObject(Right->NetRefHandle, Join->NetRefHandle);
		Bottom = Join;
	}

	// NewRoot needs a parent so the check walks the whole chain instead of taking the early out.
	UReplicatedTestObject* NewRootParent = Server->CreateObject();
	UReplicatedTestObject* NewRoot = Server->CreateObject();
	Bridge->AddDependentObject(NewRootParent->NetRefHandle, NewRoot->NetRefHandle);
	Bridge->AddDependentObject(NewRoot->NetRefHandle, Top->NetRefHandle);
	UE_NET_ASSERT_TRUE(HasDependentObject(NewRoot->NetRefHandle, Top->NetRefHandle));

	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		FTestEnsureScope EnsureScope;
		Bridge->AddDependentObject(Bottom->NetRefHandle, Top->NetRefHandle);
		Bridge->AddCreationDependencyLink(Bottom->NetRefHandle, Top->NetRefHandle);
	}
	UE_NET_ASSERT_FALSE(HasDependentObject(Bottom->NetRefHandle, Top->NetRefHandle));
	UE_NET_ASSERT_FALSE(HasCreationDependency(Bottom->NetRefHandle, Top->NetRefHandle));
}

}
