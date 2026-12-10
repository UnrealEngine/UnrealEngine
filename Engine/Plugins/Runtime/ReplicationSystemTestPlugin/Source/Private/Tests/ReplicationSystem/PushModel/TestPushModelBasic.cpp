// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ReplicationProtocol.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Misc/EnumClassFlags.h"
#include "Net/Core/DirtyNetObjectTracker/GlobalDirtyNetObjectTracker.h"
#include "Net/Core/NetHandle/NetHandleManager.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#if UE_NET_WITH_LOW_LEVEL_TESTS && WITH_PUSH_MODEL

namespace UE::Net::Private
{

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicTraitsOfFullyPushBasedObjects)
{
	UTestPushModelObject* PushModelObject = GetServer()->CreateObject<UTestPushModelObject>();
	UTestReplicatedIrisPushModelObject* IrisPushModelObject = GetServer()->CreateObject<UTestReplicatedIrisPushModelObject>();
	UpdateAndSend();

	UE_NET_ASSERT_NE(GetClientInstance(PushModelObject), nullptr);
	UE_NET_ASSERT_NE(GetClientInstance(IrisPushModelObject), nullptr);

	const EReplicationInstanceProtocolTraits FullPushBasedTraits = EReplicationInstanceProtocolTraits::HasPushBasedDirtiness | EReplicationInstanceProtocolTraits::HasFullPushBasedDirtiness;

	const EReplicationInstanceProtocolTraits PushModelObjectTraits = GetInstanceTraits(PushModelObject);
	UE_NET_ASSERT_TRUE(EnumHasAllFlags(PushModelObjectTraits, FullPushBasedTraits));
	UE_NET_ASSERT_TRUE(EnumHasAnyFlags(PushModelObjectTraits, EReplicationInstanceProtocolTraits::HasObjectReference));
	UE_NET_ASSERT_FALSE(EnumHasAnyFlags(PushModelObjectTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance));
	UE_NET_ASSERT_TRUE(IsPolledOnlyWhenDirty(PushModelObject));

	const EReplicationInstanceProtocolTraits IrisPushModelObjectTraits = GetInstanceTraits(IrisPushModelObject);
	UE_NET_ASSERT_TRUE(EnumHasAllFlags(IrisPushModelObjectTraits, FullPushBasedTraits));
	UE_NET_ASSERT_FALSE(EnumHasAnyFlags(IrisPushModelObjectTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance));
	UE_NET_ASSERT_TRUE(IsPolledOnlyWhenDirty(IrisPushModelObject));
}

static void RunBasicIntMarkedReplicatesUnmarkedDoesNotTest(FTestPushModelFixture& Fixture)
{
	UTestPushModelObject* ServerObject = Fixture.GetServer()->CreateObject<UTestPushModelObject>();
	Fixture.UpdateAndSend();

	const UTestPushModelObject* ClientObject = Fixture.GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetIntA(1);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);

	ServerObject->IntA = 2;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);

	ServerObject->MarkIntADirty();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 2);

	bool bWasQuantized = true;
	Fixture.UpdateAndSendWithProbe([&Fixture, ServerObject, &bWasQuantized]()
	{
		bWasQuantized = Fixture.IsDirtyObjectToQuantize(ServerObject);
	});
	UE_NET_ASSERT_FALSE(bWasQuantized);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 2);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, BasicIntMarkedReplicatesUnmarkedDoesNot, RunBasicIntMarkedReplicatesUnmarkedDoesNotTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, BasicIntMarkedReplicatesUnmarkedDoesNot, RunBasicIntMarkedReplicatesUnmarkedDoesNotTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPerPropertyDirtyTrackingFixture, BasicIntMarkedReplicatesUnmarkedDoesNot, RunBasicIntMarkedReplicatesUnmarkedDoesNotTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPreFilterFixture, BasicIntMarkedReplicatesUnmarkedDoesNot, RunBasicIntMarkedReplicatesUnmarkedDoesNotTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelNoPreFilterFixture, BasicIntMarkedReplicatesUnmarkedDoesNot, RunBasicIntMarkedReplicatesUnmarkedDoesNotTest)

/** bExpectUnmarkedMemberPolled is true when marking one member makes the whole object be polled. */
static void RunBasicMarkOneMemberTest(FTestPushModelFixture& Fixture, bool bExpectUnmarkedMemberPolled)
{
	UTestPushModelObject* ServerObject = Fixture.GetServer()->CreateObject<UTestPushModelObject>();
	Fixture.UpdateAndSend();

	const UTestPushModelObject* ClientObject = Fixture.GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetIntA(3);
	ServerObject->IntB = 7;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 3);
	UE_NET_ASSERT_EQ(ClientObject->IntB, (bExpectUnmarkedMemberPolled ? 7 : 0));

	ServerObject->MarkIntBDirty();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 3);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 7);
}

static void RunBasicPerMemberIsolationTest(FTestPushModelFixture& Fixture)
{
	constexpr bool bExpectUnmarkedMemberPolled = false;
	RunBasicMarkOneMemberTest(Fixture, bExpectUnmarkedMemberPolled);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, BasicPerMemberIsolation, RunBasicPerMemberIsolationTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, BasicPerMemberIsolation, RunBasicPerMemberIsolationTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPreFilterFixture, BasicPerMemberIsolation, RunBasicPerMemberIsolationTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelNoPreFilterFixture, BasicPerMemberIsolation, RunBasicPerMemberIsolationTest)

static void RunBasicPerPropertyTrackingOffMarkRepollsWholeObjectTest(FTestPushModelFixture& Fixture)
{
	constexpr bool bExpectUnmarkedMemberPolled = true;
	RunBasicMarkOneMemberTest(Fixture, bExpectUnmarkedMemberPolled);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelNoPerPropertyDirtyTrackingFixture, BasicPerPropertyTrackingOffMarkRepollsWholeObject, RunBasicPerPropertyTrackingOffMarkRepollsWholeObjectTest)

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicFloatMarkedReplicatesUnmarkedDoesNot)
{
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetFloatA(1.5f);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->FloatA, 1.5f);

	ServerObject->FloatA = 2.5f;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->FloatA, 1.5f);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicStructMarkedReplicatesUnmarkedDoesNot)
{
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->StructA.IntValue = 5;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->StructA.IntValue, 0);

	ServerObject->MarkStructADirty();
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->StructA.IntValue, 5);

	FTestPushModelStruct NewStruct;
	NewStruct.IntValue = 6;
	NewStruct.ObjectRef = nullptr;
	ServerObject->SetStructA(NewStruct);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->StructA.IntValue, 6);
	UE_NET_ASSERT_TRUE(ClientObject->StructA.ObjectRef == nullptr);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicDynamicArrayMarkedReplicatesUnmarkedDoesNot)
{
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetIntArray({1, 2, 3});
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntArray.Num(), 3);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[0], 1);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[1], 2);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[2], 3);

	ServerObject->IntArray[1] = 20;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntArray[1], 2);

	// Both the earlier unmarked element change and this one must be sent.
	ServerObject->IntArray[2] = 30;
	ServerObject->MarkIntArrayDirty();
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntArray.Num(), 3);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[0], 1);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[1], 20);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[2], 30);

	ServerObject->IntArray.Add(4);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntArray.Num(), 3);

	ServerObject->MarkIntArrayDirty();
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntArray.Num(), 4);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[3], 4);

	ServerObject->IntArray.Reset();
	ServerObject->MarkIntArrayDirty();
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntArray.Num(), 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicStaticArrayElementsAreMarkedIndividually)
{
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetStaticArrayElement(1, static_cast<int8>(5));
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[1], static_cast<int8>(5));

	ServerObject->StaticArray[2] = static_cast<int8>(6);
	ServerObject->SetStaticArrayElement(3, static_cast<int8>(7));
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[2], static_cast<int8>(0));
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[3], static_cast<int8>(7));

	ServerObject->MarkStaticArrayDirty();
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[0], static_cast<int8>(0));
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[1], static_cast<int8>(5));
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[2], static_cast<int8>(6));
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[3], static_cast<int8>(7));
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicObjectReferenceMarkedReplicatesUnmarkedDoesNot)
{
	UTestReplicatedIrisObject* RefA = GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = GetServer()->CreateObject();
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	const UObject* ClientRefA = GetClientInstance(RefA);
	const UObject* ClientRefB = GetClientInstance(RefB);
	UE_NET_ASSERT_NE(ClientRefA, nullptr);
	UE_NET_ASSERT_NE(ClientRefB, nullptr);

	ServerObject->SetRawObjectRef(RefA);
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef == ClientRefA);

	ServerObject->RawObjectRef = RefB;
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef == ClientRefA);

	ServerObject->SetRawObjectRef(nullptr);
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef == nullptr);

	ServerObject->SetWeakObjectRef(RefB);
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientObject->WeakObjectRef.Get() == ClientRefB);

	ServerObject->WeakObjectRef = RefA;
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(ClientObject->WeakObjectRef.Get() == ClientRefB);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicFirstPollIsFullWithoutMark)
{
	UTestReplicatedIrisObject* RefA = GetServer()->CreateObject();
	UpdateAndSend();

	const UObject* ClientRefA = GetClientInstance(RefA);
	UE_NET_ASSERT_NE(ClientRefA, nullptr);

	UTestPushModelObject* ServerObject = NewObject<UTestPushModelObject>();
	ServerObject->IntA = 11;
	ServerObject->StructA.IntValue = 12;
	ServerObject->StaticArray[0] = static_cast<int8>(13);
	ServerObject->RawObjectRef = RefA;
	GetServer()->CreatedObjects.Add(TStrongObjectPtr<UObject>(ServerObject));
	GetServer()->ReplicationBridge->BeginReplication(ServerObject);

	ServerObject->IntB = 14;
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 11);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 14);
	UE_NET_ASSERT_EQ(ClientObject->StructA.IntValue, 12);
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[0], static_cast<int8>(13));
	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef == ClientRefA);

	ServerObject->IntA = 15;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 11);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicMarkUnchangedValueResetsPollMask)
{
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetIntA(3);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 3);

	ServerObject->SetIntA(ServerObject->IntA);
	bool bWasQuantized = false;
	UpdateAndSendWithProbe([this, ServerObject, &bWasQuantized]()
	{
		bWasQuantized = IsDirtyObjectToQuantize(ServerObject);
	});
	UE_NET_ASSERT_TRUE(bWasQuantized);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 3);

	// Marking another member polls the object.
	ServerObject->IntA = ServerObject->IntA + 1;
	ServerObject->SetIntB(4);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntB, 4);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 3);
}

static void RunBasicMultipleObjectsIsolationTest(FTestPushModelFixture& Fixture)
{
	UTestPushModelObject* MarkedServerObject = Fixture.GetServer()->CreateObject<UTestPushModelObject>();
	UTestPushModelObject* ModifiedServerObject = Fixture.GetServer()->CreateObject<UTestPushModelObject>();
	UTestPushModelObject* UntouchedServerObject = Fixture.GetServer()->CreateObject<UTestPushModelObject>();
	Fixture.UpdateAndSend();

	const UTestPushModelObject* MarkedClientObject = Fixture.GetClientObject<UTestPushModelObject>(MarkedServerObject);
	const UTestPushModelObject* ModifiedClientObject = Fixture.GetClientObject<UTestPushModelObject>(ModifiedServerObject);
	const UTestPushModelObject* UntouchedClientObject = Fixture.GetClientObject<UTestPushModelObject>(UntouchedServerObject);
	UE_NET_ASSERT_NE(MarkedClientObject, nullptr);
	UE_NET_ASSERT_NE(ModifiedClientObject, nullptr);
	UE_NET_ASSERT_NE(UntouchedClientObject, nullptr);

	MarkedServerObject->SetIntA(1);
	ModifiedServerObject->IntA = 2;

	bool bMarkedWasQuantized = false;
	bool bModifiedWasQuantized = true;
	bool bUntouchedWasQuantized = true;
	Fixture.UpdateAndSendWithProbe([&Fixture, MarkedServerObject, ModifiedServerObject, UntouchedServerObject, &bMarkedWasQuantized, &bModifiedWasQuantized, &bUntouchedWasQuantized]()
	{
		bMarkedWasQuantized = Fixture.IsDirtyObjectToQuantize(MarkedServerObject);
		bModifiedWasQuantized = Fixture.IsDirtyObjectToQuantize(ModifiedServerObject);
		bUntouchedWasQuantized = Fixture.IsDirtyObjectToQuantize(UntouchedServerObject);
	});
	UE_NET_ASSERT_TRUE(bMarkedWasQuantized);
	UE_NET_ASSERT_FALSE(bModifiedWasQuantized);
	UE_NET_ASSERT_FALSE(bUntouchedWasQuantized);

	UE_NET_ASSERT_EQ(MarkedClientObject->IntA, 1);
	UE_NET_ASSERT_EQ(ModifiedClientObject->IntA, 0);
	UE_NET_ASSERT_EQ(UntouchedClientObject->IntA, 0);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, BasicMultipleObjectsIsolation, RunBasicMultipleObjectsIsolationTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, BasicMultipleObjectsIsolation, RunBasicMultipleObjectsIsolationTest)

/** Marks the object dirty through the object level APIs without marking any member. */
static void RunBasicObjectLevelDirtyTest(FTestPushModelFixture& Fixture, bool bExpectPushMembersPolled)
{
	UTestPushModelObject* ServerObject = Fixture.GetServer()->CreateObject<UTestPushModelObject>();
	Fixture.UpdateAndSend();

	const UTestPushModelObject* ClientObject = Fixture.GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	const FNetRefHandle Handle = Fixture.GetHandle(ServerObject);
	UReplicationSystem* ReplicationSystem = Fixture.GetServer()->GetReplicationSystem();

	const auto UpdateAndSendWasQuantized = [&Fixture, ServerObject]()
	{
		bool bWasQuantized = false;
		Fixture.UpdateAndSendWithProbe([&Fixture, ServerObject, &bWasQuantized]()
		{
			bWasQuantized = Fixture.IsDirtyObjectToQuantize(ServerObject);
		});
		return bWasQuantized;
	};

	ServerObject->IntA = 5;
	ReplicationSystem->MarkDirty(Handle);
	UE_NET_ASSERT_TRUE(UpdateAndSendWasQuantized());
	UE_NET_ASSERT_EQ(ClientObject->IntA, (bExpectPushMembersPolled ? 5 : 0));

	ServerObject->IntA = 6;
	ReplicationSystem->ForceNetUpdate(Handle);
	UE_NET_ASSERT_TRUE(UpdateAndSendWasQuantized());
	UE_NET_ASSERT_EQ(ClientObject->IntA, (bExpectPushMembersPolled ? 6 : 0));

	ServerObject->IntA = 7;
	FGlobalDirtyNetObjectTracker::MarkNetObjectStateDirty(FNetHandleManager::GetOrCreateNetHandle(ServerObject));
	UE_NET_ASSERT_TRUE(UpdateAndSendWasQuantized());
	UE_NET_ASSERT_EQ(ClientObject->IntA, (bExpectPushMembersPolled ? 7 : 0));
}

static void RunBasicObjectLevelDirtyDoesNotRepollPushMembersTest(FTestPushModelFixture& Fixture)
{
	constexpr bool bExpectPushMembersPolled = false;
	RunBasicObjectLevelDirtyTest(Fixture, bExpectPushMembersPolled);
}

static void RunBasicObjectLevelDirtyRepollsPushMembersWithoutPerPropertyTrackingTest(FTestPushModelFixture& Fixture)
{
	constexpr bool bExpectPushMembersPolled = true;
	RunBasicObjectLevelDirtyTest(Fixture, bExpectPushMembersPolled);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, BasicObjectLevelDirtyDoesNotRepollPushMembers, RunBasicObjectLevelDirtyDoesNotRepollPushMembersTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPerPropertyDirtyTrackingFixture, BasicObjectLevelDirtyRepollsPushMembersWithoutPerPropertyTracking, RunBasicObjectLevelDirtyRepollsPushMembersWithoutPerPropertyTrackingTest)

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicPushModelModeOffUnmarkedChangesReplicate)
{
	SetConsoleVariable(TEXT("net.Iris.PushModelMode"), TEXT("0"));

	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->IntA = 1;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);

	ServerObject->SetIntB(2);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntB, 2);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicLateJoinerGetsLastMarkedState)
{
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetIntA(5);
	ServerObject->IntB = 9;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 5);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 0);

	FReplicationSystemTestClient* LateJoiningClient = AddClient();
	UpdateAndSend();

	const UTestPushModelObject* LateJoiningClientObject = GetClientObject<UTestPushModelObject>(ServerObject, LateJoiningClient);
	UE_NET_ASSERT_NE(LateJoiningClientObject, nullptr);
	UE_NET_ASSERT_EQ(LateJoiningClientObject->IntA, 5);
	UE_NET_ASSERT_EQ(LateJoiningClientObject->IntB, 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, BasicLostPacketResendsMarkedChange)
{
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetIntA(1);
	UpdateAndSend(DoNotDeliverPacket);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 0);

	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);
}

}

#endif
