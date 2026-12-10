// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridgeConfig.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/WorldLocations.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilterDefinitions.h"
#include "Iris/ReplicationSystem/Prioritization/NetObjectPrioritizerDefinitions.h"
#include "Tests/ReplicationSystem/Filtering/MockNetObjectFilter.h"
#include "Tests/ReplicationSystem/Prioritization/MockNetObjectPrioritizer.h"
#include "Tests/ReplicationSystem/ReplicationSystemConfigOverrideTestFixture.h"
#include "Tests/ScopedCDOProperty.h"

namespace UE::Net::Private
{

/**
 * Validates FReplicationSystemParams::bDisableSpatialFilters
 */
class FTestDisableSpatialFiltersFixture : public FReplicationSystemConfigOverrideRPCTestFixture
{
	using Super = FReplicationSystemConfigOverrideRPCTestFixture;

protected:
	virtual void SetUp() override
	{
		TArray<FNetObjectFilterDefinition> TestFilterDefinitions;
		{
			FNetObjectFilterDefinition& GridWorldLocDefinition = TestFilterDefinitions.Emplace_GetRef();
			GridWorldLocDefinition.FilterName = "NetObjectGridWorldLocFilter";
			GridWorldLocDefinition.ClassName = "/Script/IrisCore.NetObjectGridWorldLocFilter";
			GridWorldLocDefinition.ConfigClassName = "/Script/IrisCore.NetObjectGridFilterConfig";
		}
		{
			FNetObjectFilterDefinition& MockDefinition = TestFilterDefinitions.Emplace_GetRef();
			MockDefinition.FilterName = "MockFilter";
			MockDefinition.ClassName = "/Script/ReplicationSystemTestPlugin.MockNetObjectFilter";
			MockDefinition.ConfigClassName = "/Script/ReplicationSystemTestPlugin.MockNetObjectFilterConfig";
		}
		FilterDefinitionsGuard.Set(TestFilterDefinitions);

		// The single definition makes the mock prioritizer handle 0, i.e. DefaultSpatialNetObjectPrioritizerHandle.
		TArray<FNetObjectPrioritizerDefinition> TestPrioritizerDefinitions;
		{
			FNetObjectPrioritizerDefinition& MockDefinition = TestPrioritizerDefinitions.Emplace_GetRef();
			MockDefinition.PrioritizerName = FName("MockPrioritizer");
			MockDefinition.ClassName = FName("/Script/ReplicationSystemTestPlugin.MockNetObjectPrioritizer");
			MockDefinition.ConfigClassName = FName("/Script/ReplicationSystemTestPlugin.MockNetObjectPrioritizerConfig");
		}
		PrioritizerDefinitionsGuard.Set(TestPrioritizerDefinitions);

		// Only used by tests that enable the default spatial filter for all classes.
		DefaultSpatialFilterNameGuard.Set(FName("NetObjectGridWorldLocFilter"));

		Super::SetUp();
	}

	virtual void TearDown() override
	{
		Super::TearDown();
		FilterDefinitionsGuard.Restore();
		PrioritizerDefinitionsGuard.Restore();
		DefaultSpatialFilterNameGuard.Restore();
	}

	void CreateServerForTest(bool bDisableSpatialFilters=true)
	{
		OverrideServerConfig.bDisableSpatialFilters = bDisableSpatialFilters;
		CreateServer(OverrideServerConfig);

		WorldLocFilterHandle = Server->GetReplicationSystem()->GetFilterHandle("NetObjectGridWorldLocFilter");
		MockFilterHandle = Server->GetReplicationSystem()->GetFilterHandle("MockFilter");
		MockNetObjectFilter = CastChecked<UMockNetObjectFilter>(Server->GetReplicationSystem()->GetFilter("MockFilter"));

		UMockNetObjectFilter::FFunctionCallSetup MockCallSetup;
		MockCallSetup.AddObject.bReturnValue = true;
		MockCallSetup.Filter.bFilterOutByDefault = true;
		MockNetObjectFilter->SetFunctionCallSetup(MockCallSetup);

		MockNetObjectPrioritizer = ExactCast<UMockNetObjectPrioritizer>(Server->GetReplicationSystem()->GetPrioritizer(FName("MockPrioritizer")));

		UMockNetObjectPrioritizer::FFunctionCallSetup MockPrioritizerCallSetup;
		MockPrioritizerCallSetup.AddObject.ReturnValue = true;
		MockNetObjectPrioritizer->SetFunctionCallSetup(MockPrioritizerCallSetup);
		MockNetObjectPrioritizer->ResetFunctionCallStatus();
	}

	/** Every replicated object reports a world location far outside the client's cull distance. */
	void SetFarWorldLocationFunctor()
	{
		Server->GetReplicationBridge()->SetExternalWorldLocationUpdateFunctor([](FNetRefHandle NetHandle, const UObject* ReplicatedObject, FVector& OutLocation, float& OutCullDistance)
		{
			OutLocation = FVector(1000000.0, 1000000.0, 0.0);
			OutCullDistance = 1500.0f;
		});
	}

	FReplicationSystemTestClient* CreateClientWithViewAtOrigin()
	{
		FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);

		FReplicationView ReplicationView;
		ReplicationView.Views.Emplace_GetRef().Pos = FVector::ZeroVector;
		Server->GetReplicationSystem()->SetReplicationView(Client->ConnectionIdOnServer, ReplicationView);

		return Client;
	}

protected:
	FNetObjectFilterHandle WorldLocFilterHandle = InvalidNetObjectFilterHandle;
	FNetObjectFilterHandle MockFilterHandle = InvalidNetObjectFilterHandle;
	UMockNetObjectFilter* MockNetObjectFilter = nullptr;
	UMockNetObjectPrioritizer* MockNetObjectPrioritizer = nullptr;

private:
	TScopedCDOProperty<UNetObjectFilterDefinitions, TArray<FNetObjectFilterDefinition>> FilterDefinitionsGuard{FName("NetObjectFilterDefinitions")};
	TScopedCDOProperty<UNetObjectPrioritizerDefinitions, TArray<FNetObjectPrioritizerDefinition>> PrioritizerDefinitionsGuard{FName("NetObjectPrioritizerDefinitions")};
	TScopedCDOProperty<UObjectReplicationBridgeConfig, FName> DefaultSpatialFilterNameGuard{FName("DefaultSpatialFilterName")};
};

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, SpatialFilteredObjectIsAlwaysRelevantWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, WorldLocFilterHandle));

	FReplicationSystemTestClient* Client = CreateClientWithViewAtOrigin();

	Server->UpdateAndSend({ Client });

	// The grid filter would cull the object. Disabled spatial filters make it always relevant instead.
	UE_NET_ASSERT_NE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, SpatialFilterAssignedAtBeginReplicationIsIgnoredWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	Params.bUseClassConfigDynamicFilter = false;
	Params.bUseExplicitDynamicFilter = true;
	Params.ExplicitDynamicFilterName = FName("NetObjectGridWorldLocFilter");
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	FReplicationSystemTestClient* Client = CreateClientWithViewAtOrigin();

	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_NE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, NonSpatialFilterStillAppliesWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	// Set the object to be filtered by the MockFilter
	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, MockFilterHandle));

	FReplicationSystemTestClient* Client = CreateClientWithViewAtOrigin();

	Server->UpdateAndSend({ Client });

	// The mock filter lacks the Spatial trait so it must keep filtering the object out.
	UE_NET_ASSERT_EQ(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, SwitchingFromNonSpatialToSpatialFilterMakesObjectAlwaysRelevantWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	// Set the object to be filtered by the MockFilter
	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, MockFilterHandle));

	FReplicationSystemTestClient* Client = CreateClientWithViewAtOrigin();

	Server->UpdateAndSend({ Client });

	// Object should be filtered out
	UE_NET_ASSERT_EQ(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle), nullptr);

	// Now set the object to be filtered by a spatial filter
	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, WorldLocFilterHandle));

	Server->UpdateAndSend({ Client });

	// Object should be relevant now
	UE_NET_ASSERT_NE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, ObjectKeepsWorldLocationCacheWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, WorldLocFilterHandle));

	const FInternalNetRefIndex ObjectIndex = Server->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager().GetInternalIndex(ServerObject->NetRefHandle);
	UE_NET_ASSERT_NE(ObjectIndex, InvalidInternalNetRefIndex);
	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->GetWorldLocations().HasInfoForObject(ObjectIndex));
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, ObjectIsStillPrioritizedWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, WorldLocFilterHandle));

	FReplicationSystemTestClient* Client = CreateClientWithViewAtOrigin();

	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_GT(MockNetObjectPrioritizer->GetFunctionCallStatus().SuccessfulCallCounts.Prioritize, 0U);
	UE_NET_ASSERT_NE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, SpatialFilterAssignedAtBeginReplicationStillRequiresFrequentWorldLocationUpdatesWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	Params.bUseClassConfigDynamicFilter = false;
	Params.bUseExplicitDynamicFilter = true;
	Params.ExplicitDynamicFilterName = FName("NetObjectGridWorldLocFilter");
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	const FInternalNetRefIndex ObjectIndex = Server->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager().GetInternalIndex(ServerObject->NetRefHandle);
	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->GetWorldLocations().GetObjectsRequiringWorldLocationUpdates().GetBit(ObjectIndex));
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, SpatialFilterSetAfterBeginReplicationStillRequiresFrequentWorldLocationUpdatesWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	const FInternalNetRefIndex ObjectIndex = Server->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager().GetInternalIndex(ServerObject->NetRefHandle);
	UE_NET_ASSERT_FALSE(Server->GetReplicationSystem()->GetWorldLocations().GetObjectsRequiringWorldLocationUpdates().GetBit(ObjectIndex));

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, WorldLocFilterHandle));

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->GetWorldLocations().GetObjectsRequiringWorldLocationUpdates().GetBit(ObjectIndex));
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, SwitchingFromSpatialToNonSpatialFilterClearsFrequentWorldLocationUpdatesWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, WorldLocFilterHandle));

	const FInternalNetRefIndex ObjectIndex = Server->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager().GetInternalIndex(ServerObject->NetRefHandle);
	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->GetWorldLocations().GetObjectsRequiringWorldLocationUpdates().GetBit(ObjectIndex));

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, MockFilterHandle));

	UE_NET_ASSERT_FALSE(Server->GetReplicationSystem()->GetWorldLocations().GetObjectsRequiringWorldLocationUpdates().GetBit(ObjectIndex));
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, StaticPriorityIsStillAppliedWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	constexpr float StaticPriority = 4.0f;

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	Params.StaticPriority = StaticPriority;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	UE_NET_ASSERT_EQ(MockNetObjectPrioritizer->GetFunctionCallStatus().CallCounts.AddObject, 0U);

	FReplicationSystemTestClient* Client = CreateClientWithViewAtOrigin();

	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_NE(Client->GetReplicationBridge()->GetReplicatedObject(ServerObject->NetRefHandle), nullptr);

	// The static priority is what the connection ends up using rather than the default priority.
	FReplicationSystemInternal* ReplicationSystemInternal = Server->GetReplicationSystem()->GetReplicationSystemInternal();
	const FInternalNetRefIndex ObjectIndex = ReplicationSystemInternal->GetNetRefHandleManager().GetInternalIndex(ServerObject->NetRefHandle);
	UE_NET_ASSERT_EQ(ReplicationSystemInternal->GetPrioritization().GetObjectPriorityForConnection(Client->ConnectionIdOnServer, ObjectIndex), StaticPriority);
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, SetCullDistanceOverrideStillAppliesWhenSpatialFiltersAreDisabled)
{
	CreateServerForTest();
	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	UReplicatedTestObject* ServerObject = Server->CreateObject(Params);

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ServerObject->NetRefHandle, WorldLocFilterHandle));

	constexpr float OverriddenCullDistance = 5000.0f;
	Server->GetReplicationSystem()->SetCullDistanceOverride(ServerObject->NetRefHandle, OverriddenCullDistance);

	UE_NET_ASSERT_EQ(Server->GetReplicationSystem()->GetCullDistance(ServerObject->NetRefHandle), OverriddenCullDistance);
}

UE_NET_TEST_FIXTURE(FTestDisableSpatialFiltersFixture, EnablingSpatialFilterDisableAtRuntimeEvictsAlreadyFilteredObjects)
{
	// Start the server with spatial filters enabled
	constexpr bool bDisableSpatialFilters = false;
	CreateServerForTest(bDisableSpatialFilters);

	SetFarWorldLocationFunctor();

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsWorldLocationUpdate = true;
	UReplicatedTestObject* ExistingObject = Server->CreateObject(Params);

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->SetFilter(ExistingObject->NetRefHandle, WorldLocFilterHandle));

	FReplicationSystemTestClient* Client = CreateClientWithViewAtOrigin();

	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_EQ(Client->GetReplicationBridge()->GetReplicatedObject(ExistingObject->NetRefHandle), nullptr);

	// Disable spatial filters explicitly here
	Server->GetReplicationSystem()->DisableSpatialFiltering();

	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_NE(Client->GetReplicationBridge()->GetReplicatedObject(ExistingObject->NetRefHandle), nullptr);
}


} // end namespace UE::Net::Private
