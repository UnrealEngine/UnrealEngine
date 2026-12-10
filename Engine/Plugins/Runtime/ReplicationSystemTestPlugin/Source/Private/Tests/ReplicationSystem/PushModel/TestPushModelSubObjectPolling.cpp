// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"
#include "Iris/IrisConfigInternal.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Containers/ArrayView.h"

#if UE_NET_WITH_LOW_LEVEL_TESTS && WITH_PUSH_MODEL

namespace UE::Net::Private
{

namespace PushModelSubObjectPollingTest
{

constexpr uint32 RootPollPeriod = 10U;

struct FRootWithPushBasedSubObject
{
	UTestPushModelObject* ServerRoot = nullptr;
	UTestPushModelObject* ServerSubObject = nullptr;
	UTestPushModelObject* ClientRoot = nullptr;
	UTestPushModelObject* ClientSubObject = nullptr;
};

static bool HasAlwaysPolledSubObjects(const FTestPushModelFixture& Fixture, const UObject* ServerRoot)
{
	return Fixture.GetNetRefHandleManager().GetObjectsWithAlwaysPolledSubObjects().GetBit(Fixture.GetInternalIndex(ServerRoot));
}

/** Only valid between NetUpdate and PostSendUpdate. */
static bool IsInPollList(const FTestPushModelFixture& Fixture, const UObject* ServerObject)
{
	return Fixture.GetNetRefHandleManager().GetPolledObjectsInternalIndices().GetBit(Fixture.GetInternalIndex(ServerObject));
}

/** Updates until the clean root object is polled because it is due, after which it is not due for the next RootPollPeriod updates. The first due frame of an object is staggered. */
static void UpdateUntilRootObjectIsDue(FTestPushModelFixture& Fixture, const UObject* ServerRoot)
{
	bool bIsRootObjectInPollList = false;
	for (uint32 UpdateIt = 0U; UpdateIt <= RootPollPeriod && !bIsRootObjectInPollList; ++UpdateIt)
	{
		Fixture.UpdateAndSendWithProbe([&Fixture, ServerRoot, &bIsRootObjectInPollList]()
		{
			bIsRootObjectInPollList = IsInPollList(Fixture, ServerRoot);
		});
	}

	UE_NET_ASSERT_TRUE(bIsRootObjectInPollList);
}

/** Creates and replicates a frequency limited root object with a subobject, both fully push based. The root object is not due for polling during the next RootPollPeriod updates. */
static FRootWithPushBasedSubObject CreateAndReplicateRootWithPushBasedSubObject(FTestPushModelFixture& Fixture, bool bRootNeedsPreUpdate = false)
{
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = Fixture.GetServer()->ConvertPollPeriodIntoFrequency(RootPollPeriod);
	Params.bNeedsPreUpdate = bRootNeedsPreUpdate;

	FRootWithPushBasedSubObject Objects;
	Objects.ServerRoot = Fixture.GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	Objects.ServerSubObject = Fixture.GetServer()->CreateSubObject<UTestPushModelObject>(Objects.ServerRoot->NetRefHandle);
	Fixture.UpdateAndSend();

	Objects.ClientRoot = Fixture.GetClientObject<UTestPushModelObject>(Objects.ServerRoot);
	Objects.ClientSubObject = Fixture.GetClientObject<UTestPushModelObject>(Objects.ServerSubObject);
	UE_NET_ASSERT_NE(Objects.ClientRoot, nullptr);
	UE_NET_ASSERT_NE(Objects.ClientSubObject, nullptr);

	UpdateUntilRootObjectIsDue(Fixture, Objects.ServerRoot);

	return Objects;
}

static void RunCleanPushBasedSubObjectOfPolledRootObjectTest(FTestPushModelFixture& Fixture, bool bExpectSubObjectInPollList)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);

	// ForceNetUpdate also marks the root object dirty, which polls it before it is due even if push model is disabled.
	Fixture.GetServer()->ReplicationSystem->ForceNetUpdate(Objects.ServerRoot->NetRefHandle);

	bool bIsRootObjectInPollList = false;
	bool bIsSubObjectInPollList = false;
	Fixture.UpdateAndSendWithProbe([&Fixture, &Objects, &bIsRootObjectInPollList, &bIsSubObjectInPollList]()
	{
		bIsRootObjectInPollList = IsInPollList(Fixture, Objects.ServerRoot);
		bIsSubObjectInPollList = IsInPollList(Fixture, Objects.ServerSubObject);
	});

	UE_NET_ASSERT_TRUE(bIsRootObjectInPollList);
	UE_NET_ASSERT_EQ(bIsSubObjectInPollList, bExpectSubObjectInPollList);
}

static void RunSubObjectsOfRootObjectWithAlwaysPolledSubObjectTest(FTestPushModelFixture& Fixture, bool bExpectPushBasedSubObjectInPollList)
{
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = Fixture.GetServer()->ConvertPollPeriodIntoFrequency(RootPollPeriod);
	UTestPushModelObject* ServerRoot = Fixture.GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	UTestPushModelObject* PushBasedSubObject = Fixture.GetServer()->CreateSubObject<UTestPushModelObject>(ServerRoot->NetRefHandle);
	UTestReplicatedIrisObject* PolledSubObject = Fixture.GetServer()->CreateSubObject(ServerRoot->NetRefHandle);
	Fixture.UpdateAndSend();
	UpdateUntilRootObjectIsDue(Fixture, ServerRoot);

	Fixture.GetServer()->ReplicationSystem->ForceNetUpdate(ServerRoot->NetRefHandle);

	bool bIsPushBasedSubObjectInPollList = false;
	bool bIsPolledSubObjectInPollList = false;
	Fixture.UpdateAndSendWithProbe([&Fixture, PushBasedSubObject, PolledSubObject, &bIsPushBasedSubObjectInPollList, &bIsPolledSubObjectInPollList]()
	{
		bIsPushBasedSubObjectInPollList = IsInPollList(Fixture, PushBasedSubObject);
		bIsPolledSubObjectInPollList = IsInPollList(Fixture, PolledSubObject);
	});

	UE_NET_ASSERT_EQ(bIsPushBasedSubObjectInPollList, bExpectPushBasedSubObjectInPollList);
	UE_NET_ASSERT_TRUE(bIsPolledSubObjectInPollList);
}

static void RunDirtySubObjectReplicatesBeforeRootObjectIsDueTest(FTestPushModelFixture& Fixture)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);

	Objects.ServerSubObject->SetIntA(1);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Objects.ClientSubObject->IntA, 1);
}

static void RunSubObjectMarkedInRootObjectPreUpdateReplicatesInSameFrameTest(FTestPushModelFixture& Fixture)
{
	constexpr bool bRootNeedsPreUpdate = true;
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture, bRootNeedsPreUpdate);

	UTestPushModelObject* ServerRoot = Objects.ServerRoot;
	UTestPushModelObject* ServerSubObject = Objects.ServerSubObject;
	Fixture.GetServer()->GetReplicationBridge()->SetExternalPreUpdateFunctor([ServerRoot, ServerSubObject](TArrayView<UObject*> Instances, const UObjectReplicationBridge*)
	{
		if (Instances.Contains(ServerRoot))
		{
			ServerSubObject->SetIntA(ServerSubObject->IntA + 1);
		}
	});

	ServerRoot->SetIntB(2);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(ServerSubObject->IntA, 1);
	UE_NET_ASSERT_EQ(Objects.ClientRoot->IntB, 2);
	UE_NET_ASSERT_EQ(Objects.ClientSubObject->IntA, 1);
}

static void RunSubObjectMarkedAfterForcePollInRootObjectPreUpdateReplicatesInSameFrameTest(FTestPushModelFixture& Fixture)
{
	constexpr bool bRootNeedsPreUpdate = true;
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture, bRootNeedsPreUpdate);

	UTestPushModelObject* ServerRoot = Objects.ServerRoot;
	UTestPushModelObject* ServerSubObject = Objects.ServerSubObject;
	Fixture.GetServer()->GetReplicationBridge()->SetExternalPreUpdateFunctor([&Fixture, ServerRoot, ServerSubObject](TArrayView<UObject*> Instances, const UObjectReplicationBridge*)
	{
		if (Instances.Contains(ServerRoot))
		{
			ServerSubObject->SetIntA(1);
			Fixture.ForcePollObject(ServerSubObject);
			ServerSubObject->SetIntA(2);
		}
	});

	ServerRoot->SetIntB(2);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Objects.ClientRoot->IntB, 2);
	UE_NET_ASSERT_EQ(Objects.ClientSubObject->IntA, 2);
}

static void RunSubObjectMarkedWhileRootObjectIsDormantReplicatesOnFlushTest(FTestPushModelFixture& Fixture)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);
	UReplicatedTestObjectBridge* ServerBridge = Fixture.GetServer()->GetReplicationBridge();

	ServerBridge->SetObjectWantsToBeDormant(Objects.ServerRoot->NetRefHandle, true);
	Fixture.UpdateAndSend();

	Objects.ServerSubObject->SetIntA(3);
	Fixture.UpdateAndSend();

	ServerBridge->NetFlushDormantObject(Objects.ServerRoot->NetRefHandle);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Objects.ClientSubObject->IntA, 3);
}

static void RunSubObjectMarkedWhenRootObjectGoesDormantReplicatesTest(FTestPushModelFixture& Fixture)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);

	Objects.ServerSubObject->SetIntA(5);
	Fixture.GetServer()->GetReplicationBridge()->SetObjectWantsToBeDormant(Objects.ServerRoot->NetRefHandle, true);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Objects.ClientSubObject->IntA, 5);
}

static void RunSubObjectReplicatesOnRootObjectForceNetUpdateWithEnableForceNetUpdateTest(FTestPushModelFixture& Fixture)
{
	Fixture.SetConsoleVariable(TEXT("net.Iris.EnableForceNetUpdate"), TEXT("1"));

	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);

	Objects.ServerSubObject->SetIntA(7);
	Fixture.GetServer()->ReplicationSystem->ForceNetUpdate(Objects.ServerRoot->NetRefHandle);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Objects.ClientSubObject->IntA, 7);
}

static void RunSubObjectForceNetUpdateIsConsumedTest(FTestPushModelFixture& Fixture)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);

	Fixture.GetServer()->ReplicationSystem->ForceNetUpdate(Objects.ServerSubObject->NetRefHandle);
	Fixture.UpdateAndSend();

	bool bIsRootObjectInPollList = true;
	Fixture.UpdateAndSendWithProbe([&Fixture, &Objects, &bIsRootObjectInPollList]()
	{
		bIsRootObjectInPollList = IsInPollList(Fixture, Objects.ServerRoot);
	});

	UE_NET_ASSERT_FALSE(bIsRootObjectInPollList);
}

static void RunSubObjectReferenceRefreshedAfterGCWhenRootObjectIsPolledTest(FTestPushModelFixture& Fixture)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);
	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();

	Objects.ServerSubObject->SetRawObjectRef(RefA);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_TRUE(Objects.ClientSubObject->RawObjectRef == Fixture.GetClientInstance(RefA));

	Objects.ServerSubObject->RawObjectRef = RefB;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_TRUE(Objects.ClientSubObject->RawObjectRef == Fixture.GetClientInstance(RefA));

	FTestPushModelFixture::CollectGarbageNow();
	Objects.ServerRoot->SetIntA(1);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Objects.ClientRoot->IntA, 1);
	UE_NET_ASSERT_TRUE(Objects.ClientSubObject->RawObjectRef == Fixture.GetClientInstance(RefB));
}

static void RunSubObjectReferenceRefreshedAfterGCWhenRootObjectWithAlwaysPolledSubObjectIsPolledTest(FTestPushModelFixture& Fixture)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);
	Fixture.GetServer()->CreateSubObject(Objects.ServerRoot->NetRefHandle);
	UE_NET_ASSERT_TRUE(HasAlwaysPolledSubObjects(Fixture, Objects.ServerRoot));

	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();

	Objects.ServerSubObject->SetRawObjectRef(RefA);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_TRUE(Objects.ClientSubObject->RawObjectRef == Fixture.GetClientInstance(RefA));

	Objects.ServerSubObject->RawObjectRef = RefB;
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_TRUE(Objects.ClientSubObject->RawObjectRef == Fixture.GetClientInstance(RefA));

	FTestPushModelFixture::CollectGarbageNow();
	Objects.ServerRoot->SetIntA(1);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Objects.ClientRoot->IntA, 1);
	UE_NET_ASSERT_TRUE(Objects.ClientSubObject->RawObjectRef == Fixture.GetClientInstance(RefB));
}

static void RunSubObjectReferenceRefreshedWhenRootObjectIsPolledUpdatesAfterGCTest(FTestPushModelFixture& Fixture)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);
	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();

	Objects.ServerSubObject->SetRawObjectRef(RefA);
	Fixture.UpdateAndSend();
	Objects.ServerSubObject->RawObjectRef = RefB;

	FTestPushModelFixture::CollectGarbageNow();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_TRUE(Objects.ClientSubObject->RawObjectRef == Fixture.GetClientInstance(RefA));

	Objects.ServerRoot->SetIntA(1);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Objects.ClientRoot->IntA, 1);
	UE_NET_ASSERT_TRUE(Objects.ClientSubObject->RawObjectRef == Fixture.GetClientInstance(RefB));
}

static void RunGCAffectedSubObjectIsPolledOnceWithRootObjectTest(FTestPushModelFixture& Fixture, bool bExpectSubObjectInSecondPollList)
{
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture);
	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	Objects.ServerSubObject->SetRawObjectRef(RefA);
	Fixture.UpdateAndSend();

	FTestPushModelFixture::CollectGarbageNow();

	bool bIsSubObjectInPollList = false;
	auto ProbeSubObject = [&Fixture, &Objects, &bIsSubObjectInPollList]()
	{
		bIsSubObjectInPollList = IsInPollList(Fixture, Objects.ServerSubObject);
	};

	Objects.ServerRoot->SetIntA(1);
	Fixture.UpdateAndSendWithProbe(ProbeSubObject);
	UE_NET_ASSERT_TRUE(bIsSubObjectInPollList);

	Objects.ServerRoot->SetIntA(2);
	Fixture.UpdateAndSendWithProbe(ProbeSubObject);
	UE_NET_ASSERT_EQ(bIsSubObjectInPollList, bExpectSubObjectInSecondPollList);
}

static void RunSubObjectsMarkedInRootObjectPreUpdateTest(FTestPushModelFixture& Fixture, bool bExpectCleanSubObjectInPollList)
{
	constexpr bool bRootNeedsPreUpdate = true;
	const FRootWithPushBasedSubObject Objects = CreateAndReplicateRootWithPushBasedSubObject(Fixture, bRootNeedsPreUpdate);

	constexpr uint32 MarkedSubObjectCount = 8U;
	TArray<UTestPushModelObject*> ServerSubObjectsToMark;
	for (uint32 SubObjectIt = 0U; SubObjectIt < MarkedSubObjectCount; ++SubObjectIt)
	{
		ServerSubObjectsToMark.Add(Fixture.GetServer()->CreateSubObject<UTestPushModelObject>(Objects.ServerRoot->NetRefHandle));
	}
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());

	UTestPushModelObject* ServerRoot = Objects.ServerRoot;
	Fixture.GetServer()->GetReplicationBridge()->SetExternalPreUpdateFunctor([ServerRoot, ServerSubObjectsToMark](TArrayView<UObject*> Instances, const UObjectReplicationBridge*)
	{
		if (Instances.Contains(ServerRoot))
		{
			for (UTestPushModelObject* ServerSubObject : ServerSubObjectsToMark)
			{
				ServerSubObject->SetIntA(ServerSubObject->IntA + 1);
			}
		}
	});

	bool bIsCleanSubObjectInPollList = false;
	ServerRoot->SetIntB(2);
	Fixture.UpdateAndSendWithProbe([&Fixture, &Objects, &bIsCleanSubObjectInPollList]()
	{
		bIsCleanSubObjectInPollList = IsInPollList(Fixture, Objects.ServerSubObject);
	});

	UE_NET_ASSERT_EQ(bIsCleanSubObjectInPollList, bExpectCleanSubObjectInPollList);
	for (UTestPushModelObject* ServerSubObject : ServerSubObjectsToMark)
	{
		const UTestPushModelObject* ClientSubObject = Fixture.GetClientObject<UTestPushModelObject>(ServerSubObject);
		UE_NET_ASSERT_NE(ClientSubObject, nullptr);
		UE_NET_ASSERT_EQ(ClientSubObject->IntA, 1);
	}
}

/** World locations are updated before PreUpdate and polling, so only root objects dirtied before the update are visited, regardless of which subobjects are polled. */
static void RunWorldLocationsAreUpdatedForRootObjectsDirtiedBeforeUpdateTest(FTestPushModelFixture& Fixture)
{
	UReplicatedTestObjectBridge* ServerBridge = Fixture.GetServer()->GetReplicationBridge();

	TArray<const UObject*> VisitedObjects;
	ServerBridge->SetExternalWorldLocationUpdateFunctor([&VisitedObjects](FNetRefHandle NetHandle, const UObject* ReplicatedObject, FVector& OutLocation, float& OutCullDistance)
	{
		VisitedObjects.Add(ReplicatedObject);
		OutLocation = FVector::ZeroVector;
		OutCullDistance = 100.0f;
	});

	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = Fixture.GetServer()->ConvertPollPeriodIntoFrequency(RootPollPeriod);
	Params.bNeedsWorldLocationUpdate = true;
	Params.bNeedsPreUpdate = true;
	UTestPushModelObject* DirtiedRoot = Fixture.GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	UTestPushModelObject* SubObjectDirtiedInPreUpdate = Fixture.GetServer()->CreateSubObject<UTestPushModelObject>(DirtiedRoot->NetRefHandle);

	Params.bNeedsPreUpdate = false;
	UTestPushModelObject* RootWithDirtySubObject = Fixture.GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	UTestPushModelObject* DirtySubObject = Fixture.GetServer()->CreateSubObject<UTestPushModelObject>(RootWithDirtySubObject->NetRefHandle);
	UTestPushModelObject* RootDirtiedInPreUpdate = Fixture.GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	Fixture.GetServer()->CreateSubObject<UTestPushModelObject>(RootDirtiedInPreUpdate->NetRefHandle);
	UTestPushModelObject* CleanRoot = Fixture.GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	Fixture.GetServer()->CreateSubObject<UTestPushModelObject>(CleanRoot->NetRefHandle);

	// Polled every frame regardless of dirtiness, with a push based subobject that is not.
	UObjectReplicationBridge::FRootObjectReplicationParams PolledRootParams;
	PolledRootParams.bNeedsWorldLocationUpdate = true;
	UTestReplicatedIrisObject* CleanPolledRoot = Fixture.GetServer()->CreateObjectWithParams<UTestReplicatedIrisObject>(PolledRootParams);
	Fixture.GetServer()->CreateSubObject<UTestPushModelObject>(CleanPolledRoot->NetRefHandle);

	const bool bIsIdle = Fixture.UpdateAndSendUntilIdle();
	UpdateUntilRootObjectIsDue(Fixture, RootDirtiedInPreUpdate);

	VisitedObjects.Reset();
	Fixture.UpdateAndSend();
	const TArray<const UObject*> VisitedObjectsWithoutDirtyObjects = MoveTemp(VisitedObjects);

	ServerBridge->SetExternalPreUpdateFunctor([DirtiedRoot, SubObjectDirtiedInPreUpdate, RootDirtiedInPreUpdate](TArrayView<UObject*> Instances, const UObjectReplicationBridge*)
	{
		if (Instances.Contains(DirtiedRoot) && RootDirtiedInPreUpdate->IntA == 0)
		{
			SubObjectDirtiedInPreUpdate->SetIntA(1);
			RootDirtiedInPreUpdate->SetIntA(1);
		}
	});

	DirtiedRoot->SetIntA(1);
	DirtySubObject->SetIntA(1);
	VisitedObjects.Reset();
	bool bIsRootDirtiedInPreUpdateInPollList = true;
	Fixture.UpdateAndSendWithProbe([&Fixture, RootDirtiedInPreUpdate, &bIsRootDirtiedInPreUpdateInPollList]()
	{
		bIsRootDirtiedInPreUpdateInPollList = IsInPollList(Fixture, RootDirtiedInPreUpdate);
	});
	const TArray<const UObject*> VisitedObjectsWithDirtyObjects = MoveTemp(VisitedObjects);

	// Objects dirtied in the previous PreUpdate are only in the accumulated dirty objects.
	VisitedObjects.Reset();
	Fixture.UpdateAndSend();
	const TArray<const UObject*> VisitedObjectsAfterPreUpdateDirtiedObjects = MoveTemp(VisitedObjects);

	ServerBridge->SetExternalWorldLocationUpdateFunctor(nullptr);

	UE_NET_ASSERT_TRUE(bIsIdle);
	UE_NET_ASSERT_EQ(VisitedObjectsWithoutDirtyObjects.Num(), 0);
	UE_NET_ASSERT_EQ(VisitedObjectsWithDirtyObjects.Num(), 1);
	UE_NET_ASSERT_TRUE(VisitedObjectsWithDirtyObjects[0] == DirtiedRoot);
	UE_NET_ASSERT_FALSE(bIsRootDirtiedInPreUpdateInPollList);
	UE_NET_ASSERT_EQ(VisitedObjectsAfterPreUpdateDirtiedObjects.Num(), 0);

	const UTestPushModelObject* ClientRootDirtiedInPreUpdate = Fixture.GetClientObject<UTestPushModelObject>(RootDirtiedInPreUpdate);
	const UTestPushModelObject* ClientSubObjectDirtiedInPreUpdate = Fixture.GetClientObject<UTestPushModelObject>(SubObjectDirtiedInPreUpdate);
	const UTestPushModelObject* ClientDirtySubObject = Fixture.GetClientObject<UTestPushModelObject>(DirtySubObject);
	UE_NET_ASSERT_NE(ClientRootDirtiedInPreUpdate, nullptr);
	UE_NET_ASSERT_NE(ClientSubObjectDirtiedInPreUpdate, nullptr);
	UE_NET_ASSERT_NE(ClientDirtySubObject, nullptr);
	UE_NET_ASSERT_EQ(ClientRootDirtiedInPreUpdate->IntA, 1);
	UE_NET_ASSERT_EQ(ClientSubObjectDirtiedInPreUpdate->IntA, 1);
	UE_NET_ASSERT_EQ(ClientDirtySubObject->IntA, 1);
}

}

// Bookkeeping of root objects with always polled subobjects

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingRootWithOnlyPushBasedSubObjectsHasNoAlwaysPolledSubObjects)
{
	UTestPushModelObject* ServerRoot = GetServer()->CreateObject<UTestPushModelObject>();
	GetServer()->CreateSubObject<UTestPushModelObject>(ServerRoot->NetRefHandle);
	UTestReplicatedIrisObjectWithNoReplicatedMembers* SubObjectWithNothingToPoll = GetServer()->CreateSubObject<UTestReplicatedIrisObjectWithNoReplicatedMembers>(ServerRoot->NetRefHandle);

	UE_NET_ASSERT_TRUE(IsPolledOnlyWhenDirty(SubObjectWithNothingToPoll));
	UE_NET_ASSERT_FALSE(PushModelSubObjectPollingTest::HasAlwaysPolledSubObjects(*this, ServerRoot));
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingPolledSubObjectSetsHasAlwaysPolledSubObjects)
{
	UTestPushModelObject* ServerRoot = GetServer()->CreateObject<UTestPushModelObject>();
	GetServer()->CreateSubObject<UTestPushModelObject>(ServerRoot->NetRefHandle);
	UE_NET_ASSERT_FALSE(PushModelSubObjectPollingTest::HasAlwaysPolledSubObjects(*this, ServerRoot));

	UTestReplicatedIrisObject* PolledSubObject = GetServer()->CreateSubObject(ServerRoot->NetRefHandle);

	UE_NET_ASSERT_FALSE(IsPolledOnlyWhenDirty(PolledSubObject));
	UE_NET_ASSERT_TRUE(PushModelSubObjectPollingTest::HasAlwaysPolledSubObjects(*this, ServerRoot));
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingMixedSubObjectSetsHasAlwaysPolledSubObjects)
{
	UTestPushModelObject* ServerRoot = GetServer()->CreateObject<UTestPushModelObject>();
	UTestPushModelMixedObject* MixedSubObject = GetServer()->CreateSubObject<UTestPushModelMixedObject>(ServerRoot->NetRefHandle);

	UE_NET_ASSERT_FALSE(IsPolledOnlyWhenDirty(MixedSubObject));
	UE_NET_ASSERT_TRUE(PushModelSubObjectPollingTest::HasAlwaysPolledSubObjects(*this, ServerRoot));
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingNestedPolledSubObjectSetsHasAlwaysPolledSubObjectsOnRootObject)
{
	UTestPushModelObject* ServerRoot = GetServer()->CreateObject<UTestPushModelObject>();
	UTestPushModelObject* PushBasedSubObject = GetServer()->CreateSubObject<UTestPushModelObject>(ServerRoot->NetRefHandle);

	UObjectReplicationBridge::FSubObjectReplicationParams Params;
	Params.RootObjectHandle = ServerRoot->NetRefHandle;
	Params.ParentSubObjectHandle = PushBasedSubObject->NetRefHandle;
	GetServer()->CreateSubObjectWithParams<UTestReplicatedIrisObject>(Params);

	UE_NET_ASSERT_TRUE(PushModelSubObjectPollingTest::HasAlwaysPolledSubObjects(*this, ServerRoot));
	UE_NET_ASSERT_FALSE(PushModelSubObjectPollingTest::HasAlwaysPolledSubObjects(*this, PushBasedSubObject));
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingDestroyingPolledSubObjectClearsHasAlwaysPolledSubObjects)
{
	UTestPushModelObject* ServerRoot = GetServer()->CreateObject<UTestPushModelObject>();
	GetServer()->CreateSubObject<UTestPushModelObject>(ServerRoot->NetRefHandle);
	UTestReplicatedIrisObject* PolledSubObject = GetServer()->CreateSubObject(ServerRoot->NetRefHandle);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	UE_NET_ASSERT_TRUE(PushModelSubObjectPollingTest::HasAlwaysPolledSubObjects(*this, ServerRoot));

	GetServer()->DestroyObject(PolledSubObject);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	UE_NET_ASSERT_FALSE(PushModelSubObjectPollingTest::HasAlwaysPolledSubObjects(*this, ServerRoot));
}

// Poll list

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingCleanPushBasedSubObjectOfPolledRootObjectIsNotPolled)
{
	PushModelSubObjectPollingTest::RunCleanPushBasedSubObjectOfPolledRootObjectTest(*this, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingCleanPushBasedSubObjectOfPolledRootObjectIsPolledWithFullPropagation)
{
	PushModelSubObjectPollingTest::RunCleanPushBasedSubObjectOfPolledRootObjectTest(*this, true);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingCleanPushBasedSubObjectOfPolledRootObjectIsPolledWithPushModelDisabled)
{
	SetConsoleVariable(TEXT("net.Iris.PushModelMode"), TEXT("0"));
	PushModelSubObjectPollingTest::RunCleanPushBasedSubObjectOfPolledRootObjectTest(*this, true);
}

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingCleanPushBasedSubObjectOfPolledRootObjectIsPolledWithPushModelValidation)
{
	SetConsoleVariable(TEXT("net.Iris.Poll.ValidatePushModel"), TEXT("1"));
	PushModelSubObjectPollingTest::RunCleanPushBasedSubObjectOfPolledRootObjectTest(*this, true);
}
#endif

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingOnlyAlwaysPolledSubObjectsOfPolledRootObjectArePolled)
{
	PushModelSubObjectPollingTest::RunSubObjectsOfRootObjectWithAlwaysPolledSubObjectTest(*this, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingAllSubObjectsOfRootObjectWithAlwaysPolledSubObjectArePolledWithFullPropagation)
{
	PushModelSubObjectPollingTest::RunSubObjectsOfRootObjectWithAlwaysPolledSubObjectTest(*this, true);
}

// Replication, expected to behave the same with and without full propagation

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingDirtySubObjectReplicatesBeforeRootObjectIsDue, PushModelSubObjectPollingTest::RunDirtySubObjectReplicatesBeforeRootObjectIsDueTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingDirtySubObjectReplicatesBeforeRootObjectIsDue, PushModelSubObjectPollingTest::RunDirtySubObjectReplicatesBeforeRootObjectIsDueTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectMarkedInRootObjectPreUpdateReplicatesInSameFrame, PushModelSubObjectPollingTest::RunSubObjectMarkedInRootObjectPreUpdateReplicatesInSameFrameTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectMarkedInRootObjectPreUpdateReplicatesInSameFrame, PushModelSubObjectPollingTest::RunSubObjectMarkedInRootObjectPreUpdateReplicatesInSameFrameTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectMarkedAfterForcePollInRootObjectPreUpdateReplicatesInSameFrame, PushModelSubObjectPollingTest::RunSubObjectMarkedAfterForcePollInRootObjectPreUpdateReplicatesInSameFrameTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectMarkedAfterForcePollInRootObjectPreUpdateReplicatesInSameFrame, PushModelSubObjectPollingTest::RunSubObjectMarkedAfterForcePollInRootObjectPreUpdateReplicatesInSameFrameTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectMarkedWhileRootObjectIsDormantReplicatesOnFlush, PushModelSubObjectPollingTest::RunSubObjectMarkedWhileRootObjectIsDormantReplicatesOnFlushTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectMarkedWhileRootObjectIsDormantReplicatesOnFlush, PushModelSubObjectPollingTest::RunSubObjectMarkedWhileRootObjectIsDormantReplicatesOnFlushTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectMarkedWhenRootObjectGoesDormantReplicates, PushModelSubObjectPollingTest::RunSubObjectMarkedWhenRootObjectGoesDormantReplicatesTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectMarkedWhenRootObjectGoesDormantReplicates, PushModelSubObjectPollingTest::RunSubObjectMarkedWhenRootObjectGoesDormantReplicatesTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectReplicatesOnRootObjectForceNetUpdateWithEnableForceNetUpdate, PushModelSubObjectPollingTest::RunSubObjectReplicatesOnRootObjectForceNetUpdateWithEnableForceNetUpdateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectReplicatesOnRootObjectForceNetUpdateWithEnableForceNetUpdate, PushModelSubObjectPollingTest::RunSubObjectReplicatesOnRootObjectForceNetUpdateWithEnableForceNetUpdateTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectForceNetUpdateIsConsumed, PushModelSubObjectPollingTest::RunSubObjectForceNetUpdateIsConsumedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectForceNetUpdateIsConsumed, PushModelSubObjectPollingTest::RunSubObjectForceNetUpdateIsConsumedTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectReferenceRefreshedAfterGCWhenRootObjectIsPolled, PushModelSubObjectPollingTest::RunSubObjectReferenceRefreshedAfterGCWhenRootObjectIsPolledTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectReferenceRefreshedAfterGCWhenRootObjectIsPolled, PushModelSubObjectPollingTest::RunSubObjectReferenceRefreshedAfterGCWhenRootObjectIsPolledTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectReferenceRefreshedAfterGCWhenRootObjectWithAlwaysPolledSubObjectIsPolled, PushModelSubObjectPollingTest::RunSubObjectReferenceRefreshedAfterGCWhenRootObjectWithAlwaysPolledSubObjectIsPolledTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectReferenceRefreshedAfterGCWhenRootObjectWithAlwaysPolledSubObjectIsPolled, PushModelSubObjectPollingTest::RunSubObjectReferenceRefreshedAfterGCWhenRootObjectWithAlwaysPolledSubObjectIsPolledTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingSubObjectReferenceRefreshedWhenRootObjectIsPolledUpdatesAfterGC, PushModelSubObjectPollingTest::RunSubObjectReferenceRefreshedWhenRootObjectIsPolledUpdatesAfterGCTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectReferenceRefreshedWhenRootObjectIsPolledUpdatesAfterGC, PushModelSubObjectPollingTest::RunSubObjectReferenceRefreshedWhenRootObjectIsPolledUpdatesAfterGCTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, SubObjectPollingWorldLocationsAreUpdatedForRootObjectsDirtiedBeforeUpdate, PushModelSubObjectPollingTest::RunWorldLocationsAreUpdatedForRootObjectsDirtiedBeforeUpdateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingWorldLocationsAreUpdatedForRootObjectsDirtiedBeforeUpdate, PushModelSubObjectPollingTest::RunWorldLocationsAreUpdatedForRootObjectsDirtiedBeforeUpdateTest)

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingGCAffectedSubObjectIsPolledOnceWithRootObject)
{
	PushModelSubObjectPollingTest::RunGCAffectedSubObjectIsPolledOnceWithRootObjectTest(*this, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingGCAffectedSubObjectIsPolledWithRootObjectWithFullPropagation)
{
	PushModelSubObjectPollingTest::RunGCAffectedSubObjectIsPolledOnceWithRootObjectTest(*this, true);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SubObjectPollingSubObjectsMarkedInRootObjectPreUpdateReplicateInSameFrame)
{
	PushModelSubObjectPollingTest::RunSubObjectsMarkedInRootObjectPreUpdateTest(*this, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFullSubObjectPropagationFixture, SubObjectPollingSubObjectsMarkedInRootObjectPreUpdateReplicateInSameFrameWithFullPropagation)
{
	PushModelSubObjectPollingTest::RunSubObjectsMarkedInRootObjectPreUpdateTest(*this, true);
}

}

#endif
