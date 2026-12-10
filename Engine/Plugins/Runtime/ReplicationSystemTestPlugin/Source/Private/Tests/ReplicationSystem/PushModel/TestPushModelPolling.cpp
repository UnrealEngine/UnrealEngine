// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"
#include "Iris/ReplicationSystem/NetObjectGroupHandle.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/Polling/ObjectPoller.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"

#if UE_NET_WITH_LOW_LEVEL_TESTS && WITH_PUSH_MODEL

namespace UE::Net::Private
{

namespace PushModelPollingTest
{

constexpr int32 StatsTestObjectCount = 64;
constexpr int32 StatsTestMarkedObjectStride = 8;
constexpr uint32 StatsTestCleanObjectCount = static_cast<uint32>(StatsTestObjectCount - StatsTestObjectCount / StatsTestMarkedObjectStride);

static void RunStatsOnlyDirtyFullyPushObjectsArePolledTest(FTestPushModelFixture& Fixture, uint32 ExpectedSkippedObjectCount)
{
	constexpr int32 ObjectCount = StatsTestObjectCount;
	constexpr int32 MarkedObjectStride = StatsTestMarkedObjectStride;

	TArray<UTestPushModelObject*> ServerObjects;
	ServerObjects.Reserve(ObjectCount);
	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
	{
		ServerObjects.Add(Fixture.GetServer()->CreateObject<UTestPushModelObject>());
	}

	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());

	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ObjectIt += MarkedObjectStride)
	{
		ServerObjects[ObjectIt]->SetIntA(ObjectIt + 1);
	}

	FObjectPoller::FPreUpdateAndPollStats Stats;
	Fixture.UpdateAndSendWithProbe([&Fixture, &Stats]()
	{
		Stats = Fixture.PollObjects(Fixture.GetNetRefHandleManager().GetPolledObjectsInternalIndices());
	});

	UE_NET_ASSERT_EQ(Stats.PolledObjectCount, static_cast<uint32>(ObjectCount / MarkedObjectStride));
	UE_NET_ASSERT_EQ(Stats.SkippedObjectCount, ExpectedSkippedObjectCount);

	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ObjectIt += MarkedObjectStride)
	{
		const UTestPushModelObject* ClientObject = Fixture.GetClientObject<UTestPushModelObject>(ServerObjects[ObjectIt]);
		UE_NET_ASSERT_NE(ClientObject, nullptr);
		UE_NET_ASSERT_EQ(ClientObject->IntA, ObjectIt + 1);
	}
}

static void RunStatsCountSkippedCleanFullyPushObjectsTest(FTestPushModelFixture& Fixture)
{
	// Small chunks spread the objects over all poll tasks when running in parallel.
	Fixture.SetConsoleVariable(TEXT("net.Iris.NumPollingTasks"), TEXT("4"));
	Fixture.SetConsoleVariable(TEXT("net.Iris.NumWordsToInterleave"), TEXT("1"));

	constexpr uint32 ObjectCount = 256U;
	for (uint32 ObjectIt = 0U; ObjectIt < ObjectCount; ++ObjectIt)
	{
		Fixture.GetServer()->CreateObject<UTestPushModelObject>();
	}

	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());

	FObjectPoller::FPreUpdateAndPollStats Stats;
	Fixture.UpdateAndSendWithProbe([&Fixture, &Stats]()
	{
		Stats = Fixture.PollObjects(Fixture.GetNetRefHandleManager().GetPolledObjectsInternalIndices());
	});

	UE_NET_ASSERT_EQ(Stats.PolledObjectCount, 0U);
	UE_NET_ASSERT_EQ(Stats.SkippedObjectCount, ObjectCount);
}

static void RunStatsCleanObjectsWithNothingToPollAreNotPolledTest(FTestPushModelFixture& Fixture, uint32 ExpectedSkippedObjectCount)
{
	constexpr int32 ObjectCount = StatsTestObjectCount;

	TArray<UTestReplicatedIrisObjectWithNoReplicatedMembers*> ServerObjects;
	ServerObjects.Reserve(ObjectCount);
	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
	{
		ServerObjects.Add(Fixture.GetServer()->CreateObject<UTestReplicatedIrisObjectWithNoReplicatedMembers>());
	}

	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());

	for (const UTestReplicatedIrisObjectWithNoReplicatedMembers* ServerObject : ServerObjects)
	{
		UE_NET_ASSERT_FALSE(EnumHasAnyFlags(Fixture.GetInstanceTraits(ServerObject), EReplicationInstanceProtocolTraits::NeedsPoll));
		UE_NET_ASSERT_TRUE(Fixture.IsPolledOnlyWhenDirty(ServerObject));
		UE_NET_ASSERT_NE(Fixture.GetClientInstance(ServerObject), nullptr);
	}

	FObjectPoller::FPreUpdateAndPollStats Stats;
	Fixture.UpdateAndSendWithProbe([&Fixture, &Stats]()
	{
		Stats = Fixture.PollObjects(Fixture.GetNetRefHandleManager().GetPolledObjectsInternalIndices());
	});

	UE_NET_ASSERT_EQ(Stats.PolledObjectCount, 0U);
	UE_NET_ASSERT_EQ(Stats.SkippedObjectCount, ExpectedSkippedObjectCount);
}

struct FObjectPollResult
{
	bool bWasQuantized = false;
	bool bFoundIntA = false;
	bool bFoundIntB = false;
	int32 PolledIntA = -1;
	int32 PolledIntB = -1;
};

static void RunOnlyMarkedObjectsAreQuantizedTest(FTestPushModelFixture& Fixture)
{
	// Enough objects for several poll tasks to have work.
	constexpr int32 ObjectCount = 2048;

	TArray<UTestPushModelObject*> ServerObjects;
	ServerObjects.Reserve(ObjectCount);
	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
	{
		ServerObjects.Add(Fixture.GetServer()->CreateObject<UTestPushModelObject>());
	}

	// Server side only, nothing needs to reach the client.
	for (int32 FrameIt = 0; FrameIt < 2; ++FrameIt)
	{
		Fixture.GetServer()->NetUpdate();
		Fixture.GetServer()->PostSendUpdate();
	}

	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
	{
		if (ObjectIt % 7 == 0)
		{
			ServerObjects[ObjectIt]->SetIntA(1000 + ObjectIt);
		}

		if (ObjectIt % 5 == 0)
		{
			ServerObjects[ObjectIt]->IntB = 2000 + ObjectIt;
		}
	}

	TArray<FObjectPollResult> Results;
	Results.SetNum(ObjectCount);

	Fixture.GetServer()->NetUpdate();
	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
	{
		const UTestPushModelObject* ServerObject = ServerObjects[ObjectIt];
		FObjectPollResult& Result = Results[ObjectIt];
		Result.bWasQuantized = Fixture.IsDirtyObjectToQuantize(ServerObject);
		Result.bFoundIntA = Fixture.GetPolledValue(ServerObject, ServerObject, TEXT("IntA"), Result.PolledIntA);
		Result.bFoundIntB = Fixture.GetPolledValue(ServerObject, ServerObject, TEXT("IntB"), Result.PolledIntB);
	}
	Fixture.GetServer()->PostSendUpdate();

	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
	{
		const FObjectPollResult& Result = Results[ObjectIt];
		const bool bIsMarked = (ObjectIt % 7 == 0);
		const int32 ExpectedPolledIntA = bIsMarked ? 1000 + ObjectIt : 0;

		UE_NET_ASSERT_EQ(Result.bWasQuantized, bIsMarked);
		UE_NET_ASSERT_TRUE(Result.bFoundIntA);
		UE_NET_ASSERT_TRUE(Result.bFoundIntB);
		UE_NET_ASSERT_EQ(Result.PolledIntA, ExpectedPolledIntA);
		UE_NET_ASSERT_EQ(Result.PolledIntB, 0);
	}
}

}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PollingStatsOnlyDirtyFullyPushObjectsArePolled)
{
	PushModelPollingTest::RunStatsOnlyDirtyFullyPushObjectsArePolledTest(*this, 0U);
}

UE_NET_TEST_FIXTURE(FTestPushModelNoPreFilterFixture, PollingStatsOnlyDirtyFullyPushObjectsArePolled)
{
	PushModelPollingTest::RunStatsOnlyDirtyFullyPushObjectsArePolledTest(*this, PushModelPollingTest::StatsTestCleanObjectCount);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PollingStatsCleanObjectsWithNothingToPollAreNotPolled)
{
	PushModelPollingTest::RunStatsCleanObjectsWithNothingToPollAreNotPolledTest(*this, 0U);
}

UE_NET_TEST_FIXTURE(FTestPushModelNoPreFilterFixture, PollingStatsCleanObjectsWithNothingToPollAreNotPolled)
{
	PushModelPollingTest::RunStatsCleanObjectsWithNothingToPollAreNotPolledTest(*this, static_cast<uint32>(PushModelPollingTest::StatsTestObjectCount));
}

UE_NET_TEST_PUSHMODEL(FTestPushModelNoPreFilterFixture, PollingStatsCountAllSkippedCleanFullyPushObjects, PushModelPollingTest::RunStatsCountSkippedCleanFullyPushObjectsTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelNoPreFilterFixture, PollingStatsCountAllSkippedCleanFullyPushObjects, PushModelPollingTest::RunStatsCountSkippedCleanFullyPushObjectsTest)

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, PollingOnlyMarkedObjectsAreQuantized, PushModelPollingTest::RunOnlyMarkedObjectsAreQuantizedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, PollingOnlyMarkedObjectsAreQuantized, PushModelPollingTest::RunOnlyMarkedObjectsAreQuantizedTest)

UE_NET_TEST_FIXTURE(FTestPushModelParallelFixture, PollingMarkedMembersReplicateFromEveryPollTask)
{
	constexpr uint32 NumPollingTasks = 4U;
	constexpr uint32 BitsPerChunk = FNetBitArray::WordBitCount;
	SetConsoleVariable(TEXT("net.Iris.NumPollingTasks"), TEXT("4"));
	SetConsoleVariable(TEXT("net.Iris.NumWordsToInterleave"), TEXT("1"));

	UReplicationSystem* ServerReplicationSystem = GetServer()->GetReplicationSystem();
	UE_NET_ASSERT_TRUE(ServerReplicationSystem->GetReplicationSystemInternal()->AreParallelTasksAllowed());
	UE_NET_ASSERT_GT(GetNetRefHandleManager().GetAssignedInternalIndicesView().GetNumBits(), NumPollingTasks * BitsPerChunk);
	const FNetObjectGroupHandle NotReplicatedGroup = ServerReplicationSystem->GetNotReplicatedNetObjectGroup();

	// Place one replicated object in a chunk owned by each poll task. Objects landing elsewhere are excluded from replication.
	TArray<UTestPushModelObject*> ServerObjects;
	for (uint32 TaskIndex = 0U; TaskIndex < NumPollingTasks; ++TaskIndex)
	{
		UTestPushModelObject* ServerObject = nullptr;
		for (uint32 AttemptIt = 0U; AttemptIt < NumPollingTasks * BitsPerChunk && ServerObject == nullptr; ++AttemptIt)
		{
			UTestPushModelObject* Candidate = GetServer()->CreateObject<UTestPushModelObject>();
			if ((GetInternalIndex(Candidate) / BitsPerChunk) % NumPollingTasks == TaskIndex)
			{
				ServerObject = Candidate;
			}
			else
			{
				ServerReplicationSystem->AddToGroup(NotReplicatedGroup, GetHandle(Candidate));
			}
		}

		UE_NET_ASSERT_NE(ServerObject, nullptr);
		ServerObjects.Add(ServerObject);
	}

	UpdateAndSend();

	TArray<UTestPushModelObject*> ClientObjects;
	for (UTestPushModelObject* ServerObject : ServerObjects)
	{
		UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
		UE_NET_ASSERT_NE(ClientObject, nullptr);
		ClientObjects.Add(ClientObject);
	}

	for (int32 ObjectIt = 0; ObjectIt < ServerObjects.Num(); ++ObjectIt)
	{
		ServerObjects[ObjectIt]->SetIntA(ObjectIt + 1);
	}
	UpdateAndSend();
	for (int32 ObjectIt = 0; ObjectIt < ClientObjects.Num(); ++ObjectIt)
	{
		UE_NET_ASSERT_EQ(ClientObjects[ObjectIt]->IntA, ObjectIt + 1);
	}

	for (int32 ObjectIt = 0; ObjectIt < ServerObjects.Num(); ++ObjectIt)
	{
		ServerObjects[ObjectIt]->IntA = ObjectIt + 100;
	}
	UpdateAndSend();
	for (int32 ObjectIt = 0; ObjectIt < ClientObjects.Num(); ++ObjectIt)
	{
		UE_NET_ASSERT_EQ(ClientObjects[ObjectIt]->IntA, ObjectIt + 1);
	}

	for (int32 ObjectIt = 0; ObjectIt < ServerObjects.Num(); ++ObjectIt)
	{
		if (ObjectIt % 2 == 0)
		{
			ServerObjects[ObjectIt]->SetIntB(ObjectIt + 10);
		}
		else
		{
			ServerObjects[ObjectIt]->IntB = ObjectIt + 10;
		}
	}
	UpdateAndSend();
	for (int32 ObjectIt = 0; ObjectIt < ClientObjects.Num(); ++ObjectIt)
	{
		const int32 ExpectedIntB = (ObjectIt % 2 == 0) ? ObjectIt + 10 : 0;
		UE_NET_ASSERT_EQ(ClientObjects[ObjectIt]->IntB, ExpectedIntB);
	}
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PollingFrequencyLimitedMarkBypassesPollPeriod)
{
	constexpr uint32 PollPeriod = 3U;
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = GetServer()->ConvertPollPeriodIntoFrequency(PollPeriod);
	UTestPushModelObject* ServerObject = GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	UpdateAndSend();

	UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->SetIntA(1);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);

	ServerObject->IntB = 2;
	for (uint32 FrameIt = 0U; FrameIt < 2U * (PollPeriod + 1U); ++FrameIt)
	{
		UpdateAndSend();
		UE_NET_ASSERT_EQ(ClientObject->IntB, 0);
	}
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PollingFrequencyLimitedMarksWaitForDueFrameWithEnableForceNetUpdate)
{
	SetConsoleVariable(TEXT("net.Iris.EnableForceNetUpdate"), TEXT("1"));

	constexpr uint32 PollPeriod = 3U;
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = GetServer()->ConvertPollPeriodIntoFrequency(PollPeriod);
	UTestPushModelObject* ServerObject = GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	UpdateAndSend();

	UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	uint32 ArrivalFrame = 0U;
	for (uint32 Frame = 1U; Frame <= PollPeriod + 1U; ++Frame)
	{
		if (Frame == 1U)
		{
			ServerObject->SetIntA(1);
			ServerObject->FloatA = 2.0f;
		}
		else if (Frame == 2U)
		{
			ServerObject->SetIntB(3);
		}

		UpdateAndSend();

		if (ClientObject->IntA == 1)
		{
			ArrivalFrame = Frame;
			break;
		}
	}

	UE_NET_ASSERT_EQ(ArrivalFrame, PollPeriod + 1U);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 3);
	UE_NET_ASSERT_EQ(ClientObject->FloatA, 0.0f);

	for (uint32 FrameIt = 0U; FrameIt < PollPeriod + 1U; ++FrameIt)
	{
		UpdateAndSend();
		UE_NET_ASSERT_EQ(ClientObject->FloatA, 0.0f);
	}
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PollingFrequencyLimitedComponentReplicatesOnlyWhenMarked)
{
	constexpr uint32 PollPeriod = 3U;
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = GetServer()->ConvertPollPeriodIntoFrequency(PollPeriod);
	UTestReplicatedIrisObject::FComponents Components;
	Components.ObjectReferenceComponentCount = 1U;
	UTestReplicatedIrisObject* ServerHolder = GetServer()->CreateObject(Params, &Components);
	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = ServerHolder->ObjectReferenceComponents[0].Get();
	UpdateAndSend();

	UTestReplicatedIrisObject* ClientHolder = GetClientObject<UTestReplicatedIrisObject>(ServerHolder);
	UE_NET_ASSERT_NE(ClientHolder, nullptr);
	UE_NET_ASSERT_EQ(ClientHolder->ObjectReferenceComponents.Num(), 1);
	UTestReplicatedIrisPushModelComponentWithObjectReference* ClientComponent = ClientHolder->ObjectReferenceComponents[0].Get();

	ServerHolder->IntA = 1;
	ServerComponent->IntA = 2;

	uint32 ArrivalFrame = 0U;
	for (uint32 Frame = 1U; Frame <= PollPeriod + 1U; ++Frame)
	{
		UpdateAndSend();

		if (ClientHolder->IntA == 1)
		{
			ArrivalFrame = Frame;
			break;
		}
	}

	UE_NET_ASSERT_EQ(ArrivalFrame, PollPeriod + 1U);
	UE_NET_ASSERT_EQ(ClientComponent->IntA, 0);

	for (uint32 FrameIt = 0U; FrameIt < PollPeriod + 1U; ++FrameIt)
	{
		UpdateAndSend();
		UE_NET_ASSERT_EQ(ClientComponent->IntA, 0);
	}

	ServerComponent->ModifyIntA();
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientComponent->IntA, 3);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PollingDormantObjectSendsOnlyMarkedMembers)
{
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	UpdateAndSend();

	UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	UReplicatedTestObjectBridge* ServerBridge = GetServer()->GetReplicationBridge();
	const FNetRefHandle ServerHandle = GetHandle(ServerObject);

	ServerBridge->SetObjectWantsToBeDormant(ServerHandle, true);
	UpdateAndSend();

	ServerObject->SetIntA(3);
	ServerObject->IntB = 9;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 0);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 0);

	ServerBridge->NetFlushDormantObject(ServerHandle);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 3);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 0);

	ServerBridge->SetObjectWantsToBeDormant(ServerHandle, false);
	ServerObject->IntB = 10;
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntB, 0);

	ServerObject->SetIntB(11);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntB, 11);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, PollingPreUpdateMarkReplicatesInSameFrame)
{
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.bNeedsPreUpdate = true;
	UTestPushModelObject* ServerObject = GetServer()->CreateObjectWithParams<UTestPushModelObject>(Params);
	UpdateAndSend();

	UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	UReplicatedTestObjectBridge* ServerBridge = GetServer()->GetReplicationBridge();

	ServerBridge->SetExternalPreUpdateFunctor([ServerObject](TArrayView<UObject*> Instances, const UObjectReplicationBridge*)
	{
		for (UObject* Instance : Instances)
		{
			if (Instance == ServerObject)
			{
				ServerObject->SetIntA(ServerObject->IntA + 1);
			}
		}
	});
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ServerObject->IntA, 1);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);

	ServerBridge->SetExternalPreUpdateFunctor([ServerObject](TArrayView<UObject*> Instances, const UObjectReplicationBridge*)
	{
		for (UObject* Instance : Instances)
		{
			if (Instance == ServerObject)
			{
				ServerObject->IntB = ServerObject->IntB + 1;
			}
		}
	});
	UpdateAndSend();
	UE_NET_ASSERT_GT(ServerObject->IntB, 0);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 0);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);
}

}

#endif
