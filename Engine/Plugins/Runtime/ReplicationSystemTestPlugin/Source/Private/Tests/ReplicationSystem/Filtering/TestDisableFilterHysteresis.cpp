// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilterDefinitions.h"
#include "Iris/ReplicationSystem/Filtering/ReplicationFilteringConfig.h"
#include "Tests/ReplicationSystem/Filtering/MockNetObjectFilter.h"
#include "Tests/ReplicationSystem/ReplicationSystemConfigOverrideTestFixture.h"
#include "Tests/ScopedCDOProperty.h"

namespace UE::Net::Private
{

/**
 * Validates FReplicationSystemParams::bDisableAllHysteresis and UReplicationSystem::DisableFilterHysteresis.
 */
class FTestDisableFilterHysteresisFixture : public FReplicationSystemConfigOverrideRPCTestFixture
{
	using Super = FReplicationSystemConfigOverrideRPCTestFixture;

protected:
	static constexpr uint8 HysteresisFrameCount = 5;

	virtual void SetUp() override
	{
		TArray<FNetObjectFilterDefinition> TestFilterDefinitions;
		{
			FNetObjectFilterDefinition& MockDefinition = TestFilterDefinitions.Emplace_GetRef();
			MockDefinition.FilterName = "MockFilter";
			MockDefinition.ClassName = "/Script/ReplicationSystemTestPlugin.MockNetObjectFilter";
			MockDefinition.ConfigClassName = "/Script/ReplicationSystemTestPlugin.MockNetObjectFilterConfig";
		}
		{
			FNetObjectFilterDefinition& NotRoutedDefinition = TestFilterDefinitions.Emplace_GetRef();
			NotRoutedDefinition.FilterName = "NotRouted";
			NotRoutedDefinition.ClassName = "/Script/IrisCore.FilterOutNetObjectFilter";
			NotRoutedDefinition.ConfigClassName = "/Script/IrisCore.NetObjectGridFilterConfig";
		}
		FilterDefinitionsGuard.Set(TestFilterDefinitions);

		ObjectScopeHysteresisGuard.Set(true);
		DefaultHysteresisFrameCountGuard.Set(HysteresisFrameCount);
		HysteresisUpdateConnectionThrottlingGuard.Set(GetHysteresisUpdateConnectionThrottling());

		Super::SetUp();
	}

	virtual void TearDown() override
	{
		Super::TearDown();
		HysteresisUpdateConnectionThrottlingGuard.Restore();
		DefaultHysteresisFrameCountGuard.Restore();
		ObjectScopeHysteresisGuard.Restore();
		FilterDefinitionsGuard.Restore();
	}

	virtual uint8 GetHysteresisUpdateConnectionThrottling() const { return 1; }

	void CreateServerForTest(bool bDisableAllHysteresis)
	{
		OverrideServerConfig.bDisableAllHysteresis = bDisableAllHysteresis;
		CreateServer(OverrideServerConfig);

		MockFilterHandle = Server->GetReplicationSystem()->GetFilterHandle("MockFilter");
		NotRoutedFilterHandle = Server->GetReplicationSystem()->GetFilterHandle("NotRouted");
		MockNetObjectFilter = CastChecked<UMockNetObjectFilter>(Server->GetReplicationSystem()->GetFilter("MockFilter"));

		SetDynamicFilterStatus(ENetFilterStatus::Allow);
	}

	void SetDynamicFilterStatus(ENetFilterStatus FilterStatus)
	{
		UMockNetObjectFilter::FFunctionCallSetup CallSetup;
		CallSetup.AddObject.bReturnValue = true;
		CallSetup.Filter.bFilterOutByDefault = FilterStatus == ENetFilterStatus::Disallow;
		MockNetObjectFilter->SetFunctionCallSetup(CallSetup);
		MockNetObjectFilter->ResetFunctionCallStatus();
	}

	/** Creates an object using the mock filter that replicated to the client and was then filtered out, so it is kept in scope by hysteresis. */
	FNetRefHandle CreateObjectInHysteresis(FReplicationSystemTestClient* Client)
	{
		const FNetRefHandle Handle = Server->CreateObject()->NetRefHandle;
		Server->GetReplicationSystem()->SetFilter(Handle, MockFilterHandle);

		Server->UpdateAndSend({ Client });
		if (!Client->IsResolvableNetRefHandle(Handle))
		{
			return FNetRefHandle();
		}

		SetDynamicFilterStatus(ENetFilterStatus::Disallow);
		Server->UpdateAndSend({ Client });
		if (!Client->IsResolvableNetRefHandle(Handle))
		{
			return FNetRefHandle();
		}

		return Handle;
	}

protected:
	FNetObjectFilterHandle MockFilterHandle = InvalidNetObjectFilterHandle;
	FNetObjectFilterHandle NotRoutedFilterHandle = InvalidNetObjectFilterHandle;
	UMockNetObjectFilter* MockNetObjectFilter = nullptr;

private:
	TScopedCDOProperty<UNetObjectFilterDefinitions, TArray<FNetObjectFilterDefinition>> FilterDefinitionsGuard{FName("NetObjectFilterDefinitions")};
	TScopedCDOProperty<UReplicationFilteringConfig, bool> ObjectScopeHysteresisGuard{FName("bEnableObjectScopeHysteresis")};
	TScopedCDOProperty<UReplicationFilteringConfig, uint8> DefaultHysteresisFrameCountGuard{FName("DefaultHysteresisFrameCount")};
	TScopedCDOProperty<UReplicationFilteringConfig, uint8> HysteresisUpdateConnectionThrottlingGuard{FName("HysteresisUpdateConnectionThrottling")};
};

class FTestDisableFilterHysteresisWithThrottlingFixture : public FTestDisableFilterHysteresisFixture
{
protected:
	virtual uint8 GetHysteresisUpdateConnectionThrottling() const override { return 4; }
};

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, HysteresisIsDisabledWhenConfiguredAtInit)
{
	CreateServerForTest(true);

	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->IsFilterHysteresisDisabled());
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, HysteresisIsEnabledWhenNotConfiguredAtInit)
{
	CreateServerForTest(false);

	UE_NET_ASSERT_FALSE(Server->GetReplicationSystem()->IsFilterHysteresisDisabled());
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, FilteredOutObjectIsKeptInScopeWhenHysteresisIsEnabled)
{
	CreateServerForTest(false);
	FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);

	const FNetRefHandle Handle = CreateObjectInHysteresis(Client);
	UE_NET_ASSERT_TRUE_MSG(Handle.IsValid(), "Object must replicate and then be kept in scope by hysteresis");
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, FilteredOutObjectLeavesScopeImmediatelyWhenHysteresisIsDisabledAtInit)
{
	CreateServerForTest(true);
	FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);

	const FNetRefHandle Handle = Server->CreateObject()->NetRefHandle;
	Server->GetReplicationSystem()->SetFilter(Handle, MockFilterHandle);

	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Handle));

	SetDynamicFilterStatus(ENetFilterStatus::Disallow);
	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Handle));
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, DisablingHysteresisAtRuntimeFiltersOutObjectInHysteresis)
{
	CreateServerForTest(false);
	FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);

	const FNetRefHandle Handle = CreateObjectInHysteresis(Client);
	UE_NET_ASSERT_TRUE(Handle.IsValid());

	Server->GetReplicationSystem()->DisableFilterHysteresis();
	UE_NET_ASSERT_TRUE(Server->GetReplicationSystem()->IsFilterHysteresisDisabled());

	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Handle));
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, DisablingHysteresisAtRuntimeKeepsObjectFilteredBackIn)
{
	CreateServerForTest(false);
	FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);

	const FNetRefHandle Handle = CreateObjectInHysteresis(Client);
	UE_NET_ASSERT_TRUE(Handle.IsValid());

	SetDynamicFilterStatus(ENetFilterStatus::Allow);
	Server->GetReplicationSystem()->DisableFilterHysteresis();

	for (uint32 FrameIt = 0; FrameIt <= HysteresisFrameCount; ++FrameIt)
	{
		Server->UpdateAndSend({ Client });
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Handle));
	}
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, DisablingHysteresisAtRuntimeFiltersOutSubObjectsWithRoot)
{
	CreateServerForTest(false);
	FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);

	const FNetRefHandle Handle = Server->CreateObject()->NetRefHandle;
	const FNetRefHandle SubObjectHandle = Server->CreateSubObject(Handle)->NetRefHandle;
	Server->GetReplicationSystem()->SetFilter(Handle, MockFilterHandle);

	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(SubObjectHandle));

	SetDynamicFilterStatus(ENetFilterStatus::Disallow);
	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(SubObjectHandle), "Subobject must be kept in scope by its root's hysteresis");

	Server->GetReplicationSystem()->DisableFilterHysteresis();
	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Handle));
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(SubObjectHandle));
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, DisablingHysteresisAtRuntimeFiltersOutDependentObjectInHysteresis)
{
	CreateServerForTest(false);
	FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);
	UReplicationSystem* ReplicationSystem = Server->GetReplicationSystem();

	const FNetRefHandle RootHandle = Server->CreateObject()->NetRefHandle;
	const FNetRefHandle DependentHandle = Server->CreateObject()->NetRefHandle;
	ReplicationSystem->SetFilter(DependentHandle, NotRoutedFilterHandle);
	Server->GetReplicationBridge()->AddDependentObject(RootHandle, DependentHandle);

	const FNetObjectGroupHandle RootGroup = ReplicationSystem->CreateGroup(NAME_None);
	ReplicationSystem->AddToGroup(RootGroup, RootHandle);
	ReplicationSystem->AddExclusionFilterGroup(RootGroup);
	ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);

	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(DependentHandle), "Dependent object must replicate through its root");

	ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(RootHandle));
	UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(DependentHandle), "Dependent object must be kept in scope by hysteresis");

	ReplicationSystem->DisableFilterHysteresis();
	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(DependentHandle));
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, CreationDependentOfDependentObjectFilteredOutByHysteresisReplicatesAfterRuntimeDisable)
{
	CreateServerForTest(false);
	FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);
	UReplicationSystem* ReplicationSystem = Server->GetReplicationSystem();
	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	const FNetRefHandle RootHandle = Server->CreateObject()->NetRefHandle;
	const FNetRefHandle DependentHandle = Server->CreateObject()->NetRefHandle;
	const FNetRefHandle CreationDependentHandle = Server->CreateObject()->NetRefHandle;
	ReplicationSystem->SetFilter(DependentHandle, NotRoutedFilterHandle);
	Bridge->AddDependentObject(RootHandle, DependentHandle);
	Bridge->AddCreationDependencyLink(DependentHandle, CreationDependentHandle);

	const FNetObjectGroupHandle RootGroup = ReplicationSystem->CreateGroup(NAME_None);
	ReplicationSystem->AddToGroup(RootGroup, RootHandle);
	ReplicationSystem->AddExclusionFilterGroup(RootGroup);
	ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);

	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentHandle));
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(CreationDependentHandle));

	ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Disallow);
	for (uint32 FrameIt = 0; FrameIt <= 2U*HysteresisFrameCount; ++FrameIt)
	{
		Server->UpdateAndSend({ Client });
	}
	UE_NET_ASSERT_FALSE_MSG(Client->IsResolvableNetRefHandle(DependentHandle), "Dependent object must be filtered out once its hysteresis times out");
	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(CreationDependentHandle));

	ReplicationSystem->DisableFilterHysteresis();
	ReplicationSystem->SetGroupFilterStatus(RootGroup, ENetFilterStatus::Allow);
	Server->UpdateAndSend({ Client });
	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(DependentHandle));
	UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(CreationDependentHandle), "Creation dependent must replicate once its dependent object parent is back in scope");
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisFixture, ObjectFilteredOutAfterRuntimeDisableLeavesScopeImmediately)
{
	CreateServerForTest(false);
	FReplicationSystemTestClient* Client = CreateClient(OverrideClientConfig);

	Server->GetReplicationSystem()->DisableFilterHysteresis();

	const FNetRefHandle Handle = Server->CreateObject()->NetRefHandle;
	Server->GetReplicationSystem()->SetFilter(Handle, MockFilterHandle);

	Server->UpdateAndSend({ Client });
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Handle));

	SetDynamicFilterStatus(ENetFilterStatus::Disallow);
	Server->UpdateAndSend({ Client });

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Handle));
}

UE_NET_TEST_FIXTURE(FTestDisableFilterHysteresisWithThrottlingFixture, DisablingHysteresisAtRuntimeFiltersOutObjectsForAllThrottledConnections)
{
	CreateServerForTest(false);

	constexpr uint32 ClientCount = 4;
	TArray<FReplicationSystemTestClient*, TInlineAllocator<ClientCount>> TestClients;
	for (uint32 ClientIt = 0; ClientIt < ClientCount; ++ClientIt)
	{
		TestClients.Add(CreateClient(OverrideClientConfig));
	}

	const FNetRefHandle Handle = Server->CreateObject()->NetRefHandle;
	Server->GetReplicationSystem()->SetFilter(Handle, MockFilterHandle);

	Server->UpdateAndSend(TestClients);
	for (FReplicationSystemTestClient* Client : TestClients)
	{
		UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(Handle));
	}

	SetDynamicFilterStatus(ENetFilterStatus::Disallow);
	Server->UpdateAndSend(TestClients);
	for (FReplicationSystemTestClient* Client : TestClients)
	{
		UE_NET_ASSERT_TRUE_MSG(Client->IsResolvableNetRefHandle(Handle), "Object must be kept in scope by hysteresis for every connection");
	}

	Server->GetReplicationSystem()->DisableFilterHysteresis();
	Server->UpdateAndSend(TestClients);

	for (FReplicationSystemTestClient* Client : TestClients)
	{
		UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Handle));
	}
}

} // end namespace UE::Net::Private
