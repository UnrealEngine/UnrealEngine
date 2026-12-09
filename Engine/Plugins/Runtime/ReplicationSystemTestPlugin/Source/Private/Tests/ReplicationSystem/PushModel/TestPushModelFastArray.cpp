// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Iris/ReplicationSystem/LegacyPushModel.h"
#include "Iris/ReplicationSystem/ReplicationProtocol.h"
#include "Misc/EnumClassFlags.h"

#if UE_NET_WITH_LOW_LEVEL_TESTS && WITH_PUSH_MODEL

namespace UE::Net::Private
{

UE_NET_TEST_FIXTURE(FTestPushModelFixture, NativeFastArrayIsFullyPushBased)
{
	UTestPushModelNativeFastArrayObject* ServerObject = GetServer()->CreateObject<UTestPushModelNativeFastArrayObject>();
	UpdateAndSend();

	UE_NET_ASSERT_NE(GetClientInstance(ServerObject), nullptr);

	const EReplicationInstanceProtocolTraits FullPushBasedTraits = EReplicationInstanceProtocolTraits::HasPushBasedDirtiness | EReplicationInstanceProtocolTraits::HasFullPushBasedDirtiness;
	UE_NET_ASSERT_TRUE(EnumHasAllFlags(GetInstanceTraits(ServerObject), FullPushBasedTraits));
	UE_NET_ASSERT_TRUE(IsPolledOnlyWhenDirty(ServerObject));
}

static void RunNativeFastArrayItemsReplicateTest(FTestPushModelFixture& Fixture)
{
	UTestPushModelNativeFastArrayObject* ServerObject = Fixture.GetServer()->CreateObject<UTestPushModelNativeFastArrayObject>();
	Fixture.UpdateAndSend();

	const UTestPushModelNativeFastArrayObject* ClientObject = Fixture.GetClientObject<UTestPushModelNativeFastArrayObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->FastArray.AddItem(1);
	ServerObject->ConditionalFastArray.AddItem(2);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items.Num(), 1);
	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items[0].Value, 1);
	UE_NET_ASSERT_EQ(ClientObject->ConditionalFastArray.Items.Num(), 1);
	UE_NET_ASSERT_EQ(ClientObject->ConditionalFastArray.Items[0].Value, 2);

	ServerObject->FastArray.AddItemThroughBaseSerializer(3);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items.Num(), 2);
	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items[1].Value, 3);

	ServerObject->ConditionalFastArray.AddItemThroughBaseSerializer(4);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->ConditionalFastArray.Items.Num(), 2);
	UE_NET_ASSERT_EQ(ClientObject->ConditionalFastArray.Items[1].Value, 4);

	bool bWasQuantized = true;
	Fixture.UpdateAndSendWithProbe([&Fixture, ServerObject, &bWasQuantized]()
	{
		bWasQuantized = Fixture.IsDirtyObjectToQuantize(ServerObject);
	});
	UE_NET_ASSERT_FALSE(bWasQuantized);
}

// The reference is cleared by GC without the item being marked dirty. Only a fast array with a cached copy picks that up by itself.
template<typename ObjectType>
static void RunFastArrayGarbageCollectedReferenceTest(FTestPushModelFixture& Fixture, bool bExpectRefreshWithoutMark)
{
	FGarbageEliminationScope GarbageEliminationScope;

	UTestReplicatedIrisObject* ReferencedObject = Fixture.GetServer()->CreateObject();
	// Keep the client instance alive so that only replication can clear the client reference.
	ReferencedObject->bDisableMarkAsGarbage = true;
	ObjectType* ServerObject = Fixture.GetServer()->template CreateObject<ObjectType>();
	ServerObject->FastArray.AddItem(1, ReferencedObject);
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());

	const ObjectType* ClientObject = Fixture.template GetClientObject<ObjectType>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items.Num(), 1);
	UE_NET_ASSERT_TRUE(ClientObject->FastArray.Items[0].ObjectRef != nullptr);

	Fixture.GetServer()->DestroyObject(ReferencedObject);
	FTestPushModelFixture::CollectGarbageNow();
	UE_NET_ASSERT_TRUE(ServerObject->FastArray.Items[0].ObjectRef == nullptr);

	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items.Num(), 1);
	const bool bIsClientReferenceCleared = ClientObject->FastArray.Items[0].ObjectRef == nullptr;
	UE_NET_ASSERT_EQ(bIsClientReferenceCleared, bExpectRefreshWithoutMark);

	ServerObject->FastArray.MarkItemDirty(ServerObject->FastArray.Items[0]);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items.Num(), 1);
	UE_NET_ASSERT_TRUE(ClientObject->FastArray.Items[0].ObjectRef == nullptr);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, NativeFastArrayReplicatesGarbageCollectedReferenceWhenMarkedDirty)
{
	constexpr bool bExpectRefreshWithoutMark = false;
	RunFastArrayGarbageCollectedReferenceTest<UTestPushModelNativeFastArrayObject>(*this, bExpectRefreshWithoutMark);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, FastArrayRefreshesGarbageCollectedReference)
{
	constexpr bool bExpectRefreshWithoutMark = true;
	RunFastArrayGarbageCollectedReferenceTest<UTestPushModelFastArrayObject>(*this, bExpectRefreshWithoutMark);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, NativeFastArrayItemsReplicate, RunNativeFastArrayItemsReplicateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, NativeFastArrayItemsReplicate, RunNativeFastArrayItemsReplicateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPreFilterFixture, NativeFastArrayItemsReplicate, RunNativeFastArrayItemsReplicateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPerPropertyDirtyTrackingFixture, NativeFastArrayItemsReplicate, RunNativeFastArrayItemsReplicateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelSlotDirtyTrackerFixture, NativeFastArrayItemsReplicate, RunNativeFastArrayItemsReplicateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelGlobalDirtyTrackerFixture, NativeFastArrayItemsReplicate, RunNativeFastArrayItemsReplicateTest)

UE_NET_TEST_FIXTURE(FTestPushModelFixture, NativeFastArrayItemsReplicateWithPushModelDisabled)
{
	UTestPushModelNativeFastArrayObject* ServerObject = GetServer()->CreateObject<UTestPushModelNativeFastArrayObject>();
	UpdateAndSend();

	const UTestPushModelNativeFastArrayObject* ClientObject = GetClientObject<UTestPushModelNativeFastArrayObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	SetConsoleVariable(TEXT("net.IsPushModelEnabled"), TEXT("0"));
	UE_NET_ASSERT_FALSE(IsIrisPushModelEnabled());

	ServerObject->FastArray.AddItemThroughBaseSerializer(1);
	ServerObject->ConditionalFastArray.AddItemThroughBaseSerializer(2);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items.Num(), 1);
	UE_NET_ASSERT_EQ(ClientObject->FastArray.Items[0].Value, 1);
	UE_NET_ASSERT_EQ(ClientObject->ConditionalFastArray.Items.Num(), 1);
	UE_NET_ASSERT_EQ(ClientObject->ConditionalFastArray.Items[0].Value, 2);
}

}

#endif
