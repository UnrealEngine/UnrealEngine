// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Algo/AllOf.h"
#include "Algo/RandomShuffle.h"
#include "Async/ParallelFor.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/IrisConfigInternal.h"
#include "Iris/ReplicationState/ReplicationStateUtil.h"
#include "Iris/ReplicationSystem/DirtyNetObjectTracker.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ReplicationFragment.h"
#include "Iris/ReplicationSystem/ReplicationProtocol.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Math/RandomStream.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/Core/DirtyNetObjectTracker/NetSlotDirtyTracker.h"
#include "Net/Core/NetHandle/NetHandleManager.h"
#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tests/ReplicationSystem/MultiReplicationSystemsTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Templates/Casts.h"
#include "UObject/StrongObjectPtr.h"

#if UE_NET_WITH_LOW_LEVEL_TESTS && WITH_PUSH_MODEL

DEFINE_LOG_CATEGORY_STATIC(LogPushModelSlotDirtyTrackerTest, Log, All);

namespace UE::Net::Private
{

namespace PushModelSlotDirtyTrackerTest
{

static bool IsUsingSlotDirtyTracker(const FTestPushModelFixture& Fixture)
{
	return Fixture.GetServer()->GetReplicationSystem()->GetReplicationSystemInternal()->GetDirtyNetObjectTracker().IsUsingSlotDirtyTracker();
}

struct FBoundState
{
	const UObject* Owner = nullptr;
	uint64 BoundId = 0;
};

/** Returns the id each state of the object is bound with, together with the owner of its fragment. */
static TArray<FBoundState> GetBoundStates(const FTestPushModelFixture& Fixture, const UObject* ServerObject)
{
	const FNetRefHandleManager::FReplicatedObjectData& ObjectData = Fixture.GetNetRefHandleManager().GetReplicatedObjectDataNoCheck(Fixture.GetInternalIndex(ServerObject));
	const FReplicationInstanceProtocol* InstanceProtocol = ObjectData.InstanceProtocol;

	TArray<FBoundState> BoundStates;
	for (uint32 FragmentIt = 0U; FragmentIt < InstanceProtocol->FragmentCount; ++FragmentIt)
	{
		uint8* StateBuffer = InstanceProtocol->FragmentData[FragmentIt].ExternalSrcBuffer;
		if (StateBuffer == nullptr)
		{
			continue;
		}

		UObject* Owners[1] = {};
		FReplicationStateOwnerCollector OwnerCollector(Owners, UE_ARRAY_COUNT(Owners));
		InstanceProtocol->Fragments[FragmentIt]->CollectOwner(&OwnerCollector);

		const FReplicationStateHeader& Header = GetReplicationStateHeader(StateBuffer, ObjectData.Protocol->ReplicationStateDescriptors[FragmentIt]);
		BoundStates.Add({Owners[0], FReplicationStateHeaderAccessor::GetBoundId(Header)});
	}

	return BoundStates;
}

/** Returns false if no states are found, so that the check can't pass vacuously. */
static bool AreAllStatesBoundWithNetHandleId(const FTestPushModelFixture& Fixture, const UObject* ServerObject)
{
	const TArray<FBoundState> BoundStates = GetBoundStates(Fixture, ServerObject);
	const uint64 NetHandleId = FNetHandleManager::GetNetHandle(ServerObject).GetId();
	return !BoundStates.IsEmpty() && Algo::AllOf(BoundStates, [NetHandleId](const FBoundState& BoundState)
	{
		return BoundState.BoundId == NetHandleId;
	});
}

/** Benchmarks run with -NetSlotDirtyTrackerBenchmark use a larger scene with cold caches, otherwise they only check that they run. */
static bool IsBenchmarkRun()
{
	return FParse::Param(FCommandLine::Get(), TEXT("NetSlotDirtyTrackerBenchmark"));
}

/** In benchmark runs, writes a buffer larger than the cache of a core so that the timed code starts with cold caches like on a busy game thread. */
class FCacheEvictor
{
public:
	FCacheEvictor()
	{
		if (IsBenchmarkRun())
		{
			Buffer.SetNumZeroed(8 * 1024 * 1024);
		}
	}

	void Evict()
	{
		for (uint64& Value : Buffer)
		{
			++Value;
		}
	}

private:
	TArray<uint64> Buffer;
};

}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, SlotDirtyTrackerIsOnByDefault)
{
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsEnabled());
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsMultiOwnerPushModelEnabled());
	UE_NET_ASSERT_TRUE(PushModelSlotDirtyTrackerTest::IsUsingSlotDirtyTracker(*this));
}

UE_NET_TEST_FIXTURE(FTestPushModelNoMultiOwnerPushModelFixture, OnlySingleOwnerObjectsGetSlotsWithoutMultiOwnerPushModel)
{
	UE_NET_ASSERT_TRUE(PushModelSlotDirtyTrackerTest::IsUsingSlotDirtyTracker(*this));
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsMultiOwnerPushModelEnabled());

	// Creating a multi owner instance protocol logs a warning.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* SingleOwnerServerObject = Server->CreateObject<UTestPushModelObject>();
	UTestReplicatedIrisObject* MultiOwnerServerObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 2});
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(PushModelDirtySlot::GetSlotId(SingleOwnerServerObject->GetNetPushIdDynamic())));
	UE_NET_ASSERT_FALSE(EnumHasAnyFlags(GetInstanceTraits(MultiOwnerServerObject), EReplicationInstanceProtocolTraits::HasPushBasedDirtiness));
	for (const TStrongObjectPtr<UTestReplicatedIrisPushModelComponentWithObjectReference>& Component : MultiOwnerServerObject->ObjectReferenceComponents)
	{
		UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(PushModelDirtySlot::GetSlotId(Component->GetNetPushIdDynamic())));
	}
	UE_NET_ASSERT_TRUE(PushModelSlotDirtyTrackerTest::AreAllStatesBoundWithNetHandleId(*this, MultiOwnerServerObject));

	const UTestPushModelObject* SingleOwnerClientObject = GetClientObject<UTestPushModelObject>(SingleOwnerServerObject);
	UE_NET_ASSERT_NE(SingleOwnerClientObject, nullptr);
	SingleOwnerServerObject->SetIntA(3);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(SingleOwnerClientObject->IntA, 3);
}

UE_NET_TEST_FIXTURE(FTestPushModelGlobalDirtyTrackerFixture, GlobalDirtyTrackerAssignsNoSlotPushIds)
{
	UE_NET_ASSERT_FALSE(PushModelSlotDirtyTrackerTest::IsUsingSlotDirtyTracker(*this));

	UTestPushModelObject* ServerObject = Server->CreateObject<UTestPushModelObject>();
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(PushModelDirtySlot::GetSlotId(ServerObject->GetNetPushIdDynamic())));
	UE_NET_ASSERT_TRUE(PushModelSlotDirtyTrackerTest::AreAllStatesBoundWithNetHandleId(*this, ServerObject));
}

UE_NET_TEST_FIXTURE(FTestPushModelSlotDirtyTrackerFixture, MultiOwnerObjectSharesOneSlot)
{
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 2});
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	const EReplicationInstanceProtocolTraits InstanceTraits = GetInstanceTraits(ServerObject);
	UE_NET_ASSERT_TRUE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance));
	UE_NET_ASSERT_TRUE(EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness));

	const uint64 FirstPushId = ServerObject->ObjectReferenceComponents[0]->GetNetPushIdDynamic();
	const uint64 SecondPushId = ServerObject->ObjectReferenceComponents[1]->GetNetPushIdDynamic();
	const FNetSlotId SlotId = PushModelDirtySlot::GetSlotId(FirstPushId);
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
	UE_NET_ASSERT_EQ(PushModelDirtySlot::GetSlotId(SecondPushId).GetValue(), SlotId.GetValue());
	UE_NET_ASSERT_NE(PushModelDirtySlot::GetFirstBit(FirstPushId), PushModelDirtySlot::GetFirstBit(SecondPushId));

	// Each owner's first bit is where its RepIndex table starts, so the first entry with a fragment from there on is a fragment of that owner.
	const FNetRefHandleManager::FReplicatedObjectData& ObjectData = GetNetRefHandleManager().GetReplicatedObjectDataNoCheck(GetInternalIndex(ServerObject));
	const TConstArrayView<FReplicationProtocol::FRepIndexToFragmentIndex> RepIndexEntries = ObjectData.Protocol->GetPushModelRepIndexEntries();
	for (const TStrongObjectPtr<UTestReplicatedIrisPushModelComponentWithObjectReference>& Component : ServerObject->ObjectReferenceComponents)
	{
		int32 EntryIt = static_cast<int32>(PushModelDirtySlot::GetFirstBit(Component->GetNetPushIdDynamic()));
		while (EntryIt < RepIndexEntries.Num() && RepIndexEntries[EntryIt].FragmentIndex == FReplicationProtocol::FRepIndexToFragmentIndex::InvalidEntry)
		{
			++EntryIt;
		}
		UE_NET_ASSERT_TRUE(EntryIt < RepIndexEntries.Num());

		UObject* FragmentOwners[1] = {};
		FReplicationStateOwnerCollector OwnerCollector(FragmentOwners, UE_ARRAY_COUNT(FragmentOwners));
		ObjectData.InstanceProtocol->Fragments[RepIndexEntries[EntryIt].FragmentIndex]->CollectOwner(&OwnerCollector);
		UE_NET_ASSERT_TRUE(FragmentOwners[0] == Component.Get());
	}

	const uint64 NetHandleId = FNetHandleManager::GetNetHandle(ServerObject).GetId();
	int32 SlotBoundStateCount = 0;
	for (const PushModelSlotDirtyTrackerTest::FBoundState& BoundState : PushModelSlotDirtyTrackerTest::GetBoundStates(*this, ServerObject))
	{
		UE_NET_ASSERT_NE(BoundState.Owner, nullptr);
		const uint64 OwnerPushId = BoundState.Owner->GetNetPushIdDynamic();
		const bool bOwnerHasSlot = PushModelDirtySlot::GetSlotId(OwnerPushId) == SlotId;
		const uint64 ExpectedBoundId = bOwnerHasSlot ? OwnerPushId : NetHandleId;
		UE_NET_ASSERT_EQ(BoundState.BoundId, ExpectedBoundId);
		SlotBoundStateCount += bOwnerHasSlot ? 1 : 0;
	}

	UE_NET_ASSERT_GE(SlotBoundStateCount, 2);
}

static void RunMultiOwnerOnlyMarkedOwnerReplicatesTest(FTestPushModelFixture& Fixture)
{
	UTestReplicatedIrisObject* ServerObject = Fixture.GetServer()->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 2});
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());
	const UTestReplicatedIrisObject* ClientObject = Fixture.GetClientObject<UTestReplicatedIrisObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientObject->ObjectReferenceComponents.Num(), 2);

	UTestReplicatedIrisPushModelComponentWithObjectReference* FirstServerComponent = ServerObject->ObjectReferenceComponents[0].Get();
	UTestReplicatedIrisPushModelComponentWithObjectReference* SecondServerComponent = ServerObject->ObjectReferenceComponents[1].Get();
	const UTestReplicatedIrisPushModelComponentWithObjectReference* FirstClientComponent = ClientObject->ObjectReferenceComponents[0].Get();
	const UTestReplicatedIrisPushModelComponentWithObjectReference* SecondClientComponent = ClientObject->ObjectReferenceComponents[1].Get();

	FirstServerComponent->IntA = 10;
	SecondServerComponent->ModifyIntA();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(FirstClientComponent->IntA, 0);
	UE_NET_ASSERT_EQ(SecondClientComponent->IntA, SecondServerComponent->IntA);

	FirstServerComponent->ModifyIntA();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(FirstClientComponent->IntA, 11);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelSlotDirtyTrackerFixture, MultiOwnerOnlyMarkedOwnerReplicates, RunMultiOwnerOnlyMarkedOwnerReplicatesTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelSlotDirtyTrackerParallelFixture, MultiOwnerOnlyMarkedOwnerReplicates, RunMultiOwnerOnlyMarkedOwnerReplicatesTest)

// A mark of a RepIndex other than the first reaches that member of the marked owner only.
UE_NET_TEST_FIXTURE(FTestPushModelSlotDirtyTrackerFixture, MultiOwnerMarkReachesMarkedMemberOnly)
{
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 2});
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	const UTestReplicatedIrisObject* ClientObject = GetClientObject<UTestReplicatedIrisObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_EQ(ClientObject->ObjectReferenceComponents.Num(), 2);

	UTestReplicatedIrisPushModelComponentWithObjectReference* FirstServerComponent = ServerObject->ObjectReferenceComponents[0].Get();
	UTestReplicatedIrisPushModelComponentWithObjectReference* SecondServerComponent = ServerObject->ObjectReferenceComponents[1].Get();
	FirstServerComponent->RawObjectPtrRef = ServerObject;
	SecondServerComponent->RawObjectPtrRef = ServerObject;
	SecondServerComponent->IntA = 9;
	MarkComponentRawObjectRefDirty(SecondServerComponent);
	UpdateAndSend();

	const UTestReplicatedIrisPushModelComponentWithObjectReference* FirstClientComponent = ClientObject->ObjectReferenceComponents[0].Get();
	const UTestReplicatedIrisPushModelComponentWithObjectReference* SecondClientComponent = ClientObject->ObjectReferenceComponents[1].Get();
	UE_NET_ASSERT_TRUE(SecondClientComponent->RawObjectPtrRef == ClientObject);
	UE_NET_ASSERT_TRUE(FirstClientComponent->RawObjectPtrRef == nullptr);
	UE_NET_ASSERT_EQ(SecondClientComponent->IntA, 0);
}

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
UE_NET_TEST_FIXTURE(FTestPushModelSlotDirtyTrackerFixture, MultiOwnerUnmarkedWriteIsReportedAndReplicated)
{
	SetConsoleVariable(TEXT("net.Iris.Poll.ValidatePushModel"), TEXT("1"));

	UTestReplicatedIrisObject* ServerObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 2});
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	const UTestReplicatedIrisObject* ClientObject = GetClientObject<UTestReplicatedIrisObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	ServerObject->ObjectReferenceComponents[1]->IntA = 7;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->ObjectReferenceComponents[1]->IntA, 7);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	constexpr int32 ExpectedEnsureCount = DO_ENSURE ? 1 : 0;
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), ExpectedEnsureCount);
}
#endif

UE_NET_TEST_FIXTURE(FTestPushModelSlotDirtyTrackerFixture, ObjectWithOwnerOfAnotherObjectIsNotReplicated)
{
	UTestReplicatedIrisObject* FirstServerObject = Server->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1});
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = FirstServerObject->ObjectReferenceComponents[0].Get();
	const uint64 PushId = ServerComponent->GetNetPushIdDynamic();

	UTestReplicatedIrisObject* SecondServerObject = NewObject<UTestReplicatedIrisObject>();
	SecondServerObject->ObjectReferenceComponents.Emplace(ServerComponent);
	Server->CreatedObjects.Add(TStrongObjectPtr<UObject>(SecondServerObject));
	const uint32 ActiveObjectCount = GetNetRefHandleManager().GetActiveObjectCount();
	FNetRefHandle SecondHandle;
	{
		// The ensure fires once per process unless reset. The failed attach also logs an error.
		ResetEnsureState();
		FTestEnsureScope EnsureScope;
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		SecondHandle = Server->ReplicationBridge->BeginReplication(SecondServerObject);
		constexpr int32 ExpectedEnsureCount = DO_ENSURE ? 1 : 0;
		UE_NET_ASSERT_EQ(EnsureScope.GetCount(), ExpectedEnsureCount);
	}
	UE_NET_ASSERT_FALSE(SecondHandle.IsValid());
	UE_NET_ASSERT_FALSE(GetHandle(SecondServerObject).IsValid());
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	UE_NET_ASSERT_EQ(GetNetRefHandleManager().GetActiveObjectCount(), ActiveObjectCount);
	UE_NET_ASSERT_EQ(ServerComponent->GetNetPushIdDynamic(), PushId);

	const UTestReplicatedIrisObject* FirstClientObject = GetClientObject<UTestReplicatedIrisObject>(FirstServerObject);
	UE_NET_ASSERT_NE(FirstClientObject, nullptr);
	UE_NET_ASSERT_EQ(GetClientObject<UTestReplicatedIrisObject>(SecondServerObject), nullptr);

	ServerComponent->ModifyIntA();
	UpdateAndSend();
	UE_NET_ASSERT_EQ(FirstClientObject->ObjectReferenceComponents[0]->IntA, ServerComponent->IntA);
}

UE_NET_TEST_FIXTURE(FTestPushModelSlotDirtyTrackerFixture, DestroyedObjectReleasesSlot)
{
	UTestPushModelObject* ServerObject = Server->CreateObject<UTestPushModelObject>();
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	const FNetSlotId SlotId = PushModelDirtySlot::GetSlotId(ServerObject->GetNetPushIdDynamic());
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));

	Server->DestroyObject(ServerObject);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
}

UE_NET_TEST_FIXTURE(FTestPushModelSlotDirtyTrackerFixture, RestartedReplicationGetsNewSlot)
{
	UTestPushModelObject* ServerObject = Server->CreateObject<UTestPushModelObject>();
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	const FNetSlotId FirstSlotId = PushModelDirtySlot::GetSlotId(ServerObject->GetNetPushIdDynamic());

	Server->ReplicationBridge->EndReplication(ServerObject, EEndReplicationFlags::None);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(FirstSlotId));
	UE_NET_ASSERT_FALSE(PushModelDirtySlot::GetSlotId(ServerObject->GetNetPushIdDynamic()).IsValid());

	Server->ReplicationBridge->BeginReplication(ServerObject);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	const FNetSlotId SecondSlotId = PushModelDirtySlot::GetSlotId(ServerObject->GetNetPushIdDynamic());
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SecondSlotId));
	UE_NET_ASSERT_NE(FirstSlotId.GetValue(), SecondSlotId.GetValue());

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	ServerObject->SetIntA(3);
	UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 3);
}

// Replicated state must not change while it is polled and sent, between NetUpdate and PostSendUpdate. As on the map path, a mark then ensures.
UE_NET_TEST_FIXTURE(FTestPushModelSlotDirtyTrackerFixture, MarkWhileDirtyListIsLockedEnsuresAndReplicatesNextUpdate)
{
	UTestPushModelObject* ServerObject = Server->CreateObject<UTestPushModelObject>();
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	{
		// The ensure fires once per process unless reset.
		ResetEnsureState();
		FTestEnsureScope EnsureScope;
		UpdateAndSendWithProbe([ServerObject]()
		{
			ServerObject->SetIntA(5);
		});
		constexpr int32 ExpectedEnsureCount = DO_ENSURE ? 1 : 0;
		UE_NET_ASSERT_EQ(EnsureScope.GetCount(), ExpectedEnsureCount);
	}

	// Marks after the send are allowed again.
	ResetEnsureState();
	FTestEnsureScope EnsureScope;
	ServerObject->SetIntB(6);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), 0);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 5);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 6);
}

static void RunMarksFromSeveralThreadsReplicateTest(FTestPushModelFixture& Fixture)
{
	constexpr int32 ObjectCount = 256;
	TArray<UTestPushModelObject*> ServerObjects;
	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
	{
		ServerObjects.Add(Fixture.GetServer()->CreateObject<UTestPushModelObject>());
	}
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());

	ParallelFor(ObjectCount, [&ServerObjects](int32 ObjectIndex)
	{
		ServerObjects[ObjectIndex]->SetIntA(ObjectIndex + 1);
		ServerObjects[ObjectIndex]->SetIntB(ObjectIndex + 2);
	});
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());

	bool bAllReplicated = true;
	for (int32 ObjectIt = 0; ObjectIt < ObjectCount; ++ObjectIt)
	{
		const UTestPushModelObject* ClientObject = Fixture.GetClientObject<UTestPushModelObject>(ServerObjects[ObjectIt]);
		bAllReplicated &= ClientObject != nullptr && ClientObject->IntA == ObjectIt + 1 && ClientObject->IntB == ObjectIt + 2;
	}
	UE_NET_ASSERT_TRUE(bAllReplicated);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelSlotDirtyTrackerFixture, MarksFromSeveralThreadsReplicate, RunMarksFromSeveralThreadsReplicateTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelSlotDirtyTrackerParallelFixture, MarksFromSeveralThreadsReplicate, RunMarksFromSeveralThreadsReplicateTest)

// Only built where this plugin is instrumented by AutoRTFM, so that transactions can roll back.
#if UE_AUTORTFM_ENABLED
static void RunTransactionalWritesTest(FTestPushModelFixture& Fixture)
{
	AutoRTFM::Testing::FEnabledStateResetterScoped EnabledState(AutoRTFM::ForTheRuntime::AutoRTFM_Enabled);

	UTestPushModelObject* ServerObject = Fixture.GetServer()->CreateObject<UTestPushModelObject>();
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());
	const UTestPushModelObject* ClientObject = Fixture.GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	const AutoRTFM::ETransactionResult AbortResult = AutoRTFM::Transact([ServerObject]()
	{
		ServerObject->SetIntA(5);
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(AbortResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	UE_NET_ASSERT_EQ(ServerObject->IntA, 0);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 0);

	const AutoRTFM::ETransactionResult CommitResult = AutoRTFM::Transact([ServerObject]()
	{
		ServerObject->SetIntA(6);
		ServerObject->SetIntB(7);
	});
	UE_NET_ASSERT_TRUE(CommitResult == AutoRTFM::ETransactionResult::Committed);
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_EQ(ClientObject->IntA, 6);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 7);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelGlobalDirtyTrackerFixture, TransactionalWritesReplicateOnCommit, RunTransactionalWritesTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelSlotDirtyTrackerFixture, TransactionalWritesReplicateOnCommit, RunTransactionalWritesTest)
#endif

// Replication systems that replicate the same object share the slot of its push based owners.
UE_NET_TEST_FIXTURE(FMultiReplicationSystemsTestFixture, MultiOwnerObjectSharesSlotAcrossReplicationSystems)
{
	CreateServers(3U);
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsEnabled());
	for (FReplicationSystemTestServer* Server : GetAllServers())
	{
		CreateClientForServer(Server);
	}

	UTestReplicatedIrisObject* ServerObject = CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 2});
	BeginReplication(ServerObject);
	FullSendAndDeliverUpdate();

	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = ServerObject->ObjectReferenceComponents[1].Get();
	const uint64 PushId = ServerComponent->GetNetPushIdDynamic();
	const FNetSlotId SlotId = PushModelDirtySlot::GetSlotId(PushId);
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
	UE_NET_ASSERT_EQ(PushModelDirtySlot::GetSlotId(ServerObject->ObjectReferenceComponents[0]->GetNetPushIdDynamic()).GetValue(), SlotId.GetValue());

	auto GetClientComponent = [this, ServerObject](FReplicationSystemTestServer* Server) -> const UTestReplicatedIrisPushModelComponentWithObjectReference*
	{
		const FNetRefHandle RefHandle = Server->GetReplicationBridge()->GetReplicatedRefHandle(ServerObject);
		const UTestReplicatedIrisObject* ClientObject = Cast<UTestReplicatedIrisObject>(GetClients(Server)[0]->GetReplicationBridge()->GetReplicatedObject(RefHandle));
		return ClientObject != nullptr && ClientObject->ObjectReferenceComponents.Num() == 2 ? ClientObject->ObjectReferenceComponents[1].Get() : nullptr;
	};

	ServerComponent->ModifyIntA();
	FullSendAndDeliverUpdate();
	for (FReplicationSystemTestServer* Server : GetAllServers())
	{
		const UTestReplicatedIrisPushModelComponentWithObjectReference* ClientComponent = GetClientComponent(Server);
		UE_NET_ASSERT_NE(ClientComponent, nullptr);
		UE_NET_ASSERT_EQ(ClientComponent->IntA, ServerComponent->IntA);
	}

	// The slot and the push ids stay while another replication system uses them, also when one replication system ends replication and another is destroyed.
	FReplicationSystemTestServer* EndingServer = GetAllServers()[0];
	FReplicationSystemTestServer* DestroyedServer = GetAllServers()[1];
	FReplicationSystemTestServer* RemainingServer = GetAllServers()[2];
	EndReplication(EndingServer, ServerObject);
	DestroyServer(DestroyedServer);
	FullSendAndDeliverUpdate();
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
	UE_NET_ASSERT_EQ(ServerComponent->GetNetPushIdDynamic(), PushId);

	ServerComponent->ModifyIntA();
	FullSendAndDeliverUpdate();
	const UTestReplicatedIrisPushModelComponentWithObjectReference* RemainingClientComponent = GetClientComponent(RemainingServer);
	UE_NET_ASSERT_NE(RemainingClientComponent, nullptr);
	UE_NET_ASSERT_EQ(RemainingClientComponent->IntA, ServerComponent->IntA);

	// The last replication system releases the slot and clears the owners' push ids.
	EndReplication(RemainingServer, ServerObject);
	FullSendAndDeliverUpdate();
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
	for (const TStrongObjectPtr<UTestReplicatedIrisPushModelComponentWithObjectReference>& Component : ServerObject->ObjectReferenceComponents)
	{
		UE_NET_ASSERT_FALSE(PushModelDirtySlot::GetSlotId(Component->GetNetPushIdDynamic()).IsValid());
	}
}

// An owner whose push id names a slot laid out for another object makes binding, and with it replication of the object, fail.
UE_NET_TEST_FIXTURE(FMultiReplicationSystemsTestFixture, ObjectWithOwnerInSlotOfAnotherLayoutIsNotReplicated)
{
	CreateServers(2U);
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsEnabled());

	UTestReplicatedIrisObject* FirstServerObject = CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 2});
	BeginReplication(GetAllServers()[0], FirstServerObject);
	FullSendAndDeliverUpdate();

	UTestReplicatedIrisPushModelComponentWithObjectReference* SharedComponent = FirstServerObject->ObjectReferenceComponents[1].Get();
	const uint64 PushId = SharedComponent->GetNetPushIdDynamic();
	UE_NET_ASSERT_NE(PushModelDirtySlot::GetFirstBit(PushId), 0U);

	// The component's RepIndices start at another bit in this object's slot.
	UTestReplicatedIrisObject* SecondServerObject = CreateObject(UTestReplicatedIrisObject::FComponents{});
	SecondServerObject->ObjectReferenceComponents.Emplace(SharedComponent);
	FNetRefHandle SecondHandle;
	{
		// The ensure fires once per process unless reset. The failed attach also logs an error.
		ResetEnsureState();
		FTestEnsureScope EnsureScope;
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);
		SecondHandle = BeginReplication(GetAllServers()[1], SecondServerObject);
		constexpr int32 ExpectedEnsureCount = DO_ENSURE ? 1 : 0;
		UE_NET_ASSERT_EQ(EnsureScope.GetCount(), ExpectedEnsureCount);
	}
	UE_NET_ASSERT_FALSE(SecondHandle.IsValid());
	UE_NET_ASSERT_EQ(SharedComponent->GetNetPushIdDynamic(), PushId);
}

// Times marking and the server update with and without the slot dirty tracker.
// Add -trace=cpu to split the server update into its parts.
static void RunPushModelUpdateBenchmark(FTestPushModelFixture& Fixture)
{
	const bool bIsBenchmark = PushModelSlotDirtyTrackerTest::IsBenchmarkRun();
	const uint32 ObjectCount = bIsBenchmark ? 20000U : 64U;
	const uint32 DirtyObjectCount = ObjectCount / 10U;
	const uint32 Frames = bIsBenchmark ? 100U : 2U;

	PushModelSlotDirtyTrackerTest::FCacheEvictor CacheEvictor;

	TArray<UTestPushModelObject*> ServerObjects;
	for (uint32 ObjectIt = 0U; ObjectIt < ObjectCount; ++ObjectIt)
	{
		ServerObjects.Add(Fixture.GetServer()->CreateObject<UTestPushModelObject>());
	}
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle(1024U));

	// A random order keeps hardware prefetchers from hiding cache misses, which they can't do for marks from gameplay code.
	FRandomStream RandomStream(4711);
	Algo::RandomShuffle(ServerObjects, RandomStream);

	double MarkSeconds = 0.0;
	double NetUpdateSeconds = 0.0;
	for (uint32 Frame = 0U; Frame < Frames; ++Frame)
	{
		CacheEvictor.Evict();
		const double MarkStart = FPlatformTime::Seconds();
		for (uint32 DirtyIt = 0U; DirtyIt < DirtyObjectCount; ++DirtyIt)
		{
			UTestPushModelObject* ServerObject = ServerObjects[(Frame * DirtyObjectCount + DirtyIt) % ObjectCount];
			ServerObject->SetIntA(static_cast<int32>(Frame) + 1);
			ServerObject->SetFloatA(static_cast<float>(Frame));
		}
		MarkSeconds += FPlatformTime::Seconds() - MarkStart;

		CacheEvictor.Evict();
		{
			// Separates the timed updates from the setup in a trace.
			TRACE_CPUPROFILER_EVENT_SCOPE(PushModelUpdateBenchmark_NetUpdate);
			const double NetUpdateStart = FPlatformTime::Seconds();
			Fixture.UpdateAndSendWithProbe([&NetUpdateSeconds, NetUpdateStart]()
			{
				NetUpdateSeconds += FPlatformTime::Seconds() - NetUpdateStart;
			});
		}

		// Sends what didn't fit in one packet, so that each timed update starts without a backlog.
		UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle(1024U));
	}

	UE_LOGF(LogPushModelSlotDirtyTrackerTest, Display, "Slot dirty tracker %u, objects %u, dirty objects per frame %u, frames %u: mark %.3f ms per frame, NetUpdate %.3f ms per frame",
		static_cast<uint32>(PushModelSlotDirtyTrackerTest::IsUsingSlotDirtyTracker(Fixture)), ObjectCount, DirtyObjectCount, Frames, MarkSeconds * 1.0e3 / Frames, NetUpdateSeconds * 1.0e3 / Frames);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelGlobalDirtyTrackerFixture, BenchmarkPushModelUpdate, RunPushModelUpdateBenchmark)
UE_NET_TEST_PUSHMODEL(FTestPushModelSlotDirtyTrackerFixture, BenchmarkPushModelUpdate, RunPushModelUpdateBenchmark)

// Times marking and the updates of many server replication systems with the FGlobalDirtyNetObjectTracker map and with the slot dirty tracker.
class FPushModelManyReplicationSystemsBenchmarkFixture : public FMultiReplicationSystemsTestFixture
{
protected:
	struct FTimings
	{
		double MarkMilliseconds = 0.0;
		double NetUpdateMilliseconds = 0.0;
	};

	enum class EObjectLayout : uint8
	{
		ObjectsPerServer,
		SharedObjects,
	};

	FTimings Run(bool bUseSlotDirtyTracker, EObjectLayout ObjectLayout)
	{
		const bool bIsBenchmark = PushModelSlotDirtyTrackerTest::IsBenchmarkRun();
		const uint32 ServerCount = bIsBenchmark ? 128U : 4U;
		const uint32 ObjectCount = ObjectLayout == EObjectLayout::SharedObjects ? (bIsBenchmark ? 1000U : 32U) : ServerCount * (bIsBenchmark ? 200U : 16U);
		const uint32 DirtyObjectCount = ObjectCount / 10U;
		const uint32 Frames = bIsBenchmark ? 50U : 2U;

		// The mode is read when the first replication system is created, so it can only change while none exists.
		TGuardConsoleVariable<bool> UseSlotDirtyTrackerOverride(TEXT("net.Iris.UseSlotDirtyTracker"), bUseSlotDirtyTracker);

		FReplicationSystemTestNode::FReplicationSystemParamsOverride ParamsOverride;
		ParamsOverride.MaxReplicatedObjectCount = 4096U;
		ParamsOverride.InitialNetObjectListCount = 4096U;
		CreateServers(ServerCount, &ParamsOverride);
		UE_NET_ASSERT_EQ(FNetSlotDirtyTracker::IsEnabled(), bUseSlotDirtyTracker);
		const TArray<FReplicationSystemTestServer*> TestServers(GetAllServers());
		for (FReplicationSystemTestServer* Server : TestServers)
		{
			CreateClientForServer(Server);
		}

		TArray<TStrongObjectPtr<UTestPushModelObject>> Objects;
		for (uint32 ObjectIt = 0U; ObjectIt < ObjectCount; ++ObjectIt)
		{
			UTestPushModelObject* Object = NewObject<UTestPushModelObject>();
			Objects.Emplace(Object);
			if (ObjectLayout == EObjectLayout::SharedObjects)
			{
				for (FReplicationSystemTestServer* Server : TestServers)
				{
					Server->GetReplicationBridge()->BeginReplication(Object);
				}
			}
			else
			{
				TestServers[ObjectIt % ServerCount]->GetReplicationBridge()->BeginReplication(Object);
			}
		}

		FTimings Timings;
		FlushUntilIdle();

		// A random order keeps hardware prefetchers from hiding cache misses, which they can't do for marks from gameplay code.
		FRandomStream RandomStream(4711);
		Algo::RandomShuffle(Objects, RandomStream);

		PushModelSlotDirtyTrackerTest::FCacheEvictor CacheEvictor;
		for (uint32 Frame = 0U; Frame < Frames; ++Frame)
		{
			CacheEvictor.Evict();
			const double MarkStart = FPlatformTime::Seconds();
			for (uint32 DirtyIt = 0U; DirtyIt < DirtyObjectCount; ++DirtyIt)
			{
				UTestPushModelObject* Object = Objects[(Frame * DirtyObjectCount + DirtyIt) % ObjectCount].Get();
				Object->SetIntA(static_cast<int32>(Frame) + 1);
				Object->SetFloatA(static_cast<float>(Frame));
			}
			Timings.MarkMilliseconds += (FPlatformTime::Seconds() - MarkStart) * 1.0e3;

			CacheEvictor.Evict();
			UpdateAndSend(&Timings.NetUpdateMilliseconds);

			// Sends what didn't fit in one packet, so that each timed update starts without a backlog.
			FlushUntilIdle();
		}

		for (FReplicationSystemTestServer* Server : TestServers)
		{
			DestroyServer(Server);
		}

		Timings.MarkMilliseconds /= Frames;
		Timings.NetUpdateMilliseconds /= Frames;
		UE_LOGF(LogPushModelSlotDirtyTrackerTest, Display, "Slot dirty tracker %u, %ls, servers %u, objects %u, dirty objects per frame %u, frames %u: mark %.3f ms per frame, NetUpdate of all servers %.3f ms per frame",
			static_cast<uint32>(bUseSlotDirtyTracker), ObjectLayout == EObjectLayout::SharedObjects ? TEXT("shared objects") : TEXT("objects per server"), ServerCount, ObjectCount, DirtyObjectCount, Frames, Timings.MarkMilliseconds, Timings.NetUpdateMilliseconds);
		return Timings;
	}

private:
	void FlushUntilIdle()
	{
		for (uint32 Iteration = 0U; Iteration < 1024U && UpdateAndSend(nullptr); ++Iteration)
		{
		}
	}

	// Updates all servers before any PostSendUpdate, like UWorld's TickFlush and PostTickFlush. Returns true if a packet was sent.
	bool UpdateAndSend(double* OutNetUpdateMilliseconds)
	{
		TArray<TPair<FReplicationSystemTestServer*, FReplicationSystemTestClient*>> ClientsWithData;
		for (FReplicationSystemTestServer* Server : GetAllServers())
		{
			const double NetUpdateStart = FPlatformTime::Seconds();
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(PushModelManyReplicationSystemsBenchmark_NetUpdate);
				Server->NetUpdate();
			}
			if (OutNetUpdateMilliseconds != nullptr)
			{
				*OutNetUpdateMilliseconds += (FPlatformTime::Seconds() - NetUpdateStart) * 1.0e3;
			}

			for (FReplicationSystemTestClient* Client : GetClients(Server))
			{
				if (Server->SendTo(Client))
				{
					ClientsWithData.Emplace(Server, Client);
				}
			}
		}

		for (FReplicationSystemTestServer* Server : GetAllServers())
		{
			Server->PostSendUpdate();
		}

		for (const TPair<FReplicationSystemTestServer*, FReplicationSystemTestClient*>& ServerAndClient : ClientsWithData)
		{
			ServerAndClient.Key->DeliverTo(ServerAndClient.Value, DeliverPacket);
		}

		return !ClientsWithData.IsEmpty();
	}
};

UE_NET_TEST_FIXTURE(FPushModelManyReplicationSystemsBenchmarkFixture, BenchmarkManyReplicationSystems)
{
	for (const EObjectLayout ObjectLayout : {EObjectLayout::ObjectsPerServer, EObjectLayout::SharedObjects})
	{
		const FTimings GlobalTrackerTimings = Run(false, ObjectLayout);
		const FTimings SlotTrackerTimings = Run(true, ObjectLayout);
		UE_LOGF(LogPushModelSlotDirtyTrackerTest, Display, "%ls: slot dirty tracker NetUpdate takes %.0f%% of the global dirty tracker time, marks %.0f%%",
			ObjectLayout == EObjectLayout::SharedObjects ? TEXT("Shared objects") : TEXT("Objects per server"),
			SlotTrackerTimings.NetUpdateMilliseconds * 100.0 / FMath::Max(GlobalTrackerTimings.NetUpdateMilliseconds, 1.0e-6),
			SlotTrackerTimings.MarkMilliseconds * 100.0 / FMath::Max(GlobalTrackerTimings.MarkMilliseconds, 1.0e-6));
	}
}

}

#endif
