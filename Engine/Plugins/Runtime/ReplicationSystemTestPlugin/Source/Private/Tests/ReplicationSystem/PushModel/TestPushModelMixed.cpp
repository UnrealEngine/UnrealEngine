// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/ReplicationState/ReplicationStateDescriptor.h"
#include "Iris/ReplicationSystem/ReplicationFragment.h"
#include "Iris/ReplicationSystem/ReplicationProtocol.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Logging/LogScopedVerbosityOverride.h"

#if UE_NET_WITH_LOW_LEVEL_TESTS && WITH_PUSH_MODEL

namespace UE::Net::Private
{

static bool FindMixedTestFragmentTraitsForOwner(const FReplicationInstanceProtocol& InstanceProtocol, const UObject* FragmentOwner, EReplicationFragmentTraits& OutTraits)
{
	constexpr uint32 MaxOwnerCount = 1U;
	UObject* FragmentOwners[MaxOwnerCount] = {};
	FReplicationStateOwnerCollector OwnerCollector(FragmentOwners, MaxOwnerCount);
	const uint32 FragmentCount = InstanceProtocol.FragmentCount;
	for (uint32 FragmentIndex = 0; FragmentIndex < FragmentCount; ++FragmentIndex)
	{
		OwnerCollector.Reset();
		InstanceProtocol.Fragments[FragmentIndex]->CollectOwner(&OwnerCollector);
		if (OwnerCollector.GetOwnerCount() > 0U && OwnerCollector.GetOwners()[0] == FragmentOwner)
		{
			OutTraits = InstanceProtocol.FragmentData[FragmentIndex].Traits;
			return true;
		}
	}

	return false;
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, MixedTraitsForMixedStateAndPushComponentOnNonPushRoot)
{
	UTestPushModelMixedObject* MixedObject = Server->CreateObject<UTestPushModelMixedObject>();
	UTestReplicatedIrisObject* ComponentHolder = Server->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1});
	UTestReplicatedIrisPushModelComponentWithObjectReference* Component = ComponentHolder->ObjectReferenceComponents[0].Get();

	UpdateAndSend();
	UE_NET_ASSERT_NE(GetClientInstance(MixedObject), nullptr);
	UE_NET_ASSERT_NE(GetClientInstance(ComponentHolder), nullptr);

	{
		const FReplicationProtocol* Protocol = Server->GetReplicationSystem()->GetReplicationProtocol(GetHandle(MixedObject));
		UE_NET_ASSERT_NE(Protocol, nullptr);
		UE_NET_ASSERT_EQ(Protocol->ReplicationStateCount, 1U);

		const FReplicationStateDescriptor* Descriptor = Protocol->ReplicationStateDescriptors[0];
		UE_NET_ASSERT_TRUE(EnumHasAnyFlags(Descriptor->Traits, EReplicationStateTraits::HasPushBasedDirtiness));
		UE_NET_ASSERT_FALSE(EnumHasAnyFlags(Descriptor->Traits, EReplicationStateTraits::HasFullPushBasedDirtiness));

		const EReplicationInstanceProtocolTraits InstanceTraits = GetInstanceTraits(MixedObject);
		UE_NET_ASSERT_TRUE(EnumHasAllFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness | EReplicationInstanceProtocolTraits::HasObjectReference));
		UE_NET_ASSERT_FALSE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasFullPushBasedDirtiness));
		UE_NET_ASSERT_FALSE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance));
		UE_NET_ASSERT_FALSE(IsPolledOnlyWhenDirty(MixedObject));
	}

	{
		const EReplicationInstanceProtocolTraits InstanceTraits = GetInstanceTraits(ComponentHolder);
		UE_NET_ASSERT_TRUE(EnumHasAllFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness | EReplicationInstanceProtocolTraits::HasObjectReference));
		UE_NET_ASSERT_FALSE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasFullPushBasedDirtiness));
		UE_NET_ASSERT_FALSE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance));
		UE_NET_ASSERT_FALSE(IsPolledOnlyWhenDirty(ComponentHolder));

		const FReplicationInstanceProtocol* InstanceProtocol = Server->ReplicationBridge->GetReplicationInstanceProtocol(GetHandle(ComponentHolder));
		UE_NET_ASSERT_NE(InstanceProtocol, nullptr);

		EReplicationFragmentTraits ComponentFragmentTraits = EReplicationFragmentTraits::None;
		UE_NET_ASSERT_TRUE(FindMixedTestFragmentTraitsForOwner(*InstanceProtocol, Component, ComponentFragmentTraits));
		UE_NET_ASSERT_TRUE(EnumHasAllFlags(ComponentFragmentTraits, EReplicationFragmentTraits::HasPushBasedDirtiness | EReplicationFragmentTraits::HasFullPushBasedDirtiness));

		EReplicationFragmentTraits RootFragmentTraits = EReplicationFragmentTraits::None;
		UE_NET_ASSERT_TRUE(FindMixedTestFragmentTraitsForOwner(*InstanceProtocol, ComponentHolder, RootFragmentTraits));
		UE_NET_ASSERT_FALSE(EnumHasAnyFlags(RootFragmentTraits, EReplicationFragmentTraits::HasPushBasedDirtiness));
	}
}

static void RunMixedStatePushMemberPolledOnlyWhenMarkedTest(FTestPushModelFixture& Fixture)
{
	UTestPushModelMixedObject* ServerObject = Fixture.GetServer()->CreateObject<UTestPushModelMixedObject>();
	Fixture.UpdateAndSend();

	UTestPushModelMixedObject* ClientObject = Fixture.GetClientObject<UTestPushModelMixedObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->NonPushInt = 1;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->NonPushInt, 1);

	ServerObject->PushInt = 2;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->PushInt, 0);

	ServerObject->SetPushInt(3);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->PushInt, 3);

	// The non push member change makes the state dirty, which must not cause the unmarked push member to be polled.
	ServerObject->PushInt = 4;
	ServerObject->NonPushInt = 5;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->NonPushInt, 5);
	UE_NET_ASSERT_EQ(ClientObject->PushInt, 3);

	ServerObject->MarkPushIntDirty();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->PushInt, 4);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, MixedStatePushMemberPolledOnlyWhenMarked, RunMixedStatePushMemberPolledOnlyWhenMarkedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, MixedStatePushMemberPolledOnlyWhenMarked, RunMixedStatePushMemberPolledOnlyWhenMarkedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPreFilterFixture, MixedStatePushMemberPolledOnlyWhenMarked, RunMixedStatePushMemberPolledOnlyWhenMarkedTest)

UE_NET_TEST_FIXTURE(FTestPushModelFixture, MixedStateObjectReferenceMembers)
{
	UTestReplicatedIrisObject* RefTargetA = Server->CreateObject(UTestReplicatedIrisObject::FComponents{});
	UTestReplicatedIrisObject* RefTargetB = Server->CreateObject(UTestReplicatedIrisObject::FComponents{});
	UTestPushModelMixedObject* ServerObject = Server->CreateObject<UTestPushModelMixedObject>();
	UpdateAndSend();

	UTestPushModelMixedObject* ClientObject = GetClientObject<UTestPushModelMixedObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	UObject* ClientRefTargetA = GetClientInstance(RefTargetA);
	UObject* ClientRefTargetB = GetClientInstance(RefTargetB);
	UE_NET_ASSERT_NE(ClientRefTargetA, nullptr);
	UE_NET_ASSERT_NE(ClientRefTargetB, nullptr);

	ServerObject->NonPushObjectRef = RefTargetA;
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientObject->NonPushObjectRef.Get() == ClientRefTargetA);

	ServerObject->NonPushObjectRef = RefTargetB;
	ServerObject->PushObjectRef = RefTargetA;
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientObject->NonPushObjectRef.Get() == ClientRefTargetB);
	UE_NET_ASSERT_TRUE(ClientObject->PushObjectRef.Get() == nullptr);

	ServerObject->SetPushObjectRef(RefTargetB);
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientObject->PushObjectRef.Get() == ClientRefTargetB);
}

static void RunMixedPushComponentOnNonPushRootTest(FTestPushModelFixture& Fixture, bool bExpectAllMembersPolledForDirtyObject)
{
	FReplicationSystemTestServer* Server = Fixture.GetServer();
	UTestReplicatedIrisObject* RefTarget = Server->CreateObject(UTestReplicatedIrisObject::FComponents{});
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1});
	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = ServerObject->ObjectReferenceComponents[0].Get();
	Fixture.UpdateAndSend();

	UTestReplicatedIrisObject* ClientObject = Fixture.GetClientObject<UTestReplicatedIrisObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientObject->ObjectReferenceComponents.Num(), 1);
	UTestReplicatedIrisPushModelComponentWithObjectReference* ClientComponent = ClientObject->ObjectReferenceComponents[0].Get();

	UObject* ClientRefTarget = Fixture.GetClientInstance(RefTarget);
	UE_NET_ASSERT_NE(ClientRefTarget, nullptr);

	ServerObject->IntA = 1;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);

	ServerComponent->IntA = 2;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientComponent->IntA, 0);

	ServerObject->IntB = 3;
	ServerComponent->IntA = 4;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntB, 3);
	UE_NET_ASSERT_EQ(ClientComponent->IntA, 0);

	ServerComponent->ModifyIntA();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientComponent->IntA, 5);

	ServerComponent->RawObjectPtrRef = RefTarget;
	ServerComponent->ModifyIntA();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientComponent->IntA, ServerComponent->IntA);
	if (bExpectAllMembersPolledForDirtyObject)
	{
		UE_NET_ASSERT_TRUE(ClientComponent->RawObjectPtrRef.Get() == ClientRefTarget);
	}
	else
	{
		UE_NET_ASSERT_TRUE(ClientComponent->RawObjectPtrRef.Get() == nullptr);
	}

	FTestPushModelFixture::MarkComponentRawObjectRefDirty(ServerComponent);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientComponent->RawObjectPtrRef.Get() == ClientRefTarget);
}

static void RunMixedPushComponentOnNonPushRootPolledOnlyWhenMarkedTest(FTestPushModelFixture& Fixture)
{
	constexpr bool bExpectAllMembersPolledForDirtyObject = false;
	RunMixedPushComponentOnNonPushRootTest(Fixture, bExpectAllMembersPolledForDirtyObject);
}

static void RunMixedPushComponentOnNonPushRootWithoutPerPropertyDirtyTrackingTest(FTestPushModelFixture& Fixture)
{
	constexpr bool bExpectAllMembersPolledForDirtyObject = true;
	RunMixedPushComponentOnNonPushRootTest(Fixture, bExpectAllMembersPolledForDirtyObject);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, MixedPushComponentOnNonPushRootPolledOnlyWhenMarked, RunMixedPushComponentOnNonPushRootPolledOnlyWhenMarkedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, MixedPushComponentOnNonPushRootPolledOnlyWhenMarked, RunMixedPushComponentOnNonPushRootPolledOnlyWhenMarkedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPreFilterFixture, MixedPushComponentOnNonPushRootPolledOnlyWhenMarked, RunMixedPushComponentOnNonPushRootPolledOnlyWhenMarkedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelNoPreFilterFixture, MixedPushComponentOnNonPushRootPolledOnlyWhenMarked, RunMixedPushComponentOnNonPushRootPolledOnlyWhenMarkedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPerPropertyDirtyTrackingFixture, MixedPushComponentOnNonPushRootWithoutPerPropertyDirtyTracking, RunMixedPushComponentOnNonPushRootWithoutPerPropertyDirtyTrackingTest)

UE_NET_TEST_FIXTURE(FTestPushModelNoPerPropertyDirtyTrackingFixture, MixedStateWithoutPerPropertyDirtyTrackingPollsPushMembers)
{
	UTestReplicatedIrisObject* RefTarget = Server->CreateObject(UTestReplicatedIrisObject::FComponents{});
	UTestPushModelMixedObject* ServerObject = Server->CreateObject<UTestPushModelMixedObject>();
	UpdateAndSend();

	UTestPushModelMixedObject* ClientObject = GetClientObject<UTestPushModelMixedObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	UObject* ClientRefTarget = GetClientInstance(RefTarget);
	UE_NET_ASSERT_NE(ClientRefTarget, nullptr);

	ServerObject->PushInt = 1;
	ServerObject->PushObjectRef = RefTarget;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->PushInt, 1);
	UE_NET_ASSERT_TRUE(ClientObject->PushObjectRef.Get() == ClientRefTarget);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, MixedStateObjectLevelMarkDirtyDoesNotPollUnmarkedPushMember)
{
	UTestPushModelMixedObject* ServerObject = Server->CreateObject<UTestPushModelMixedObject>();
	UpdateAndSend();

	UTestPushModelMixedObject* ClientObject = GetClientObject<UTestPushModelMixedObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->PushInt = 1;
	Server->GetReplicationSystem()->MarkDirty(GetHandle(ServerObject));

	bool bWasDirtyObjectToQuantize = false;
	UpdateAndSendWithProbe([this, ServerObject, &bWasDirtyObjectToQuantize]()
	{
		bWasDirtyObjectToQuantize = IsDirtyObjectToQuantize(ServerObject);
	});

	UE_NET_ASSERT_TRUE(bWasDirtyObjectToQuantize);
	UE_NET_ASSERT_EQ(ClientObject->PushInt, 0);
}

static void RunMixedMultiOwnerInstanceFallsBackToPollingAllStateTest(FTestPushModelFixture& Fixture)
{
	// Creating a multi owner instance protocol logs a warning.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestReplicatedIrisObject* RefTarget = Fixture.GetServer()->CreateObject(UTestReplicatedIrisObject::FComponents{});
	UTestReplicatedIrisObject* ServerObject = Fixture.GetServer()->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 2});
	Fixture.UpdateAndSend();

	const EReplicationInstanceProtocolTraits InstanceTraits = Fixture.GetInstanceTraits(ServerObject);
	UE_NET_ASSERT_TRUE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance));
	UE_NET_ASSERT_FALSE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness));
	UE_NET_ASSERT_FALSE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasFullPushBasedDirtiness));
	UE_NET_ASSERT_FALSE(Fixture.IsPolledOnlyWhenDirty(ServerObject));

	UTestReplicatedIrisObject* ClientObject = Fixture.GetClientObject<UTestReplicatedIrisObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientObject->ObjectReferenceComponents.Num(), 2);

	UObject* ClientRefTarget = Fixture.GetClientInstance(RefTarget);
	UE_NET_ASSERT_NE(ClientRefTarget, nullptr);

	// Marking members of a multi owner instance is an error, so only unmarked writes are used.
	ServerObject->ObjectReferenceComponents[0]->IntA = 1;
	ServerObject->ObjectReferenceComponents[1]->RawObjectPtrRef = RefTarget;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->ObjectReferenceComponents[0]->IntA, 1);
	UE_NET_ASSERT_TRUE(ClientObject->ObjectReferenceComponents[1]->RawObjectPtrRef.Get() == ClientRefTarget);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelGlobalDirtyTrackerFixture, MixedMultiOwnerInstanceFallsBackToPollingAllState, RunMixedMultiOwnerInstanceFallsBackToPollingAllStateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoMultiOwnerPushModelFixture, MixedMultiOwnerInstanceFallsBackToPollingAllState, RunMixedMultiOwnerInstanceFallsBackToPollingAllStateTest)

UE_NET_TEST_FIXTURE(FTestPushModelFixture, MixedPushComponentOnSubObjectPolledOnlyWhenMarked)
{
	UTestReplicatedIrisObject* ServerRootObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{});
	UTestReplicatedIrisObject* ServerSubObject = Server->CreateSubObject(GetHandle(ServerRootObject), UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1});
	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = ServerSubObject->ObjectReferenceComponents[0].Get();
	UpdateAndSend();

	const EReplicationInstanceProtocolTraits InstanceTraits = GetInstanceTraits(ServerSubObject);
	UE_NET_ASSERT_TRUE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness));
	UE_NET_ASSERT_FALSE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasFullPushBasedDirtiness));
	UE_NET_ASSERT_FALSE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance));

	UTestReplicatedIrisObject* ClientSubObject = GetClientObject<UTestReplicatedIrisObject>(ServerSubObject);
	UE_NET_ASSERT_NE(ClientSubObject, nullptr);
	UE_NET_ASSERT_EQ(ClientSubObject->ObjectReferenceComponents.Num(), 1);
	UTestReplicatedIrisPushModelComponentWithObjectReference* ClientComponent = ClientSubObject->ObjectReferenceComponents[0].Get();

	ServerComponent->IntA = 10;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientComponent->IntA, 0);

	ServerComponent->ModifyIntA();
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientComponent->IntA, 11);
}

}

#endif
