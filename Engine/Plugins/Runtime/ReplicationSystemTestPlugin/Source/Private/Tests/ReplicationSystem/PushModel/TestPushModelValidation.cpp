// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/IrisConfigInternal.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/Polling/PushModelValidation.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include <limits>

#if UE_NET_WITH_LOW_LEVEL_TESTS && WITH_PUSH_MODEL && UE_NET_IRIS_VALIDATE_PUSH_MODEL

namespace UE::Net::Private
{

class FTestPushModelValidationFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override
	{
		SetConsoleVariable(TEXT("net.Iris.Poll.ValidatePushModel"), TEXT("1"));
		SetConsoleVariable(TEXT("net.Iris.UsePerPropertyDirtyTracking"), TEXT("1"));
	}
};

class FTestPushModelValidationParallelFixture : public FTestPushModelValidationFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override
	{
		FTestPushModelValidationFixture::ConfigureBeforeServerCreation();
		ServerParamsOverride.bAllowParallelTasks = true;
	}
};

class FTestPushModelValidationNoPerPropertyDirtyTrackingFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override
	{
		SetConsoleVariable(TEXT("net.Iris.Poll.ValidatePushModel"), TEXT("1"));
		SetConsoleVariable(TEXT("net.Iris.UsePerPropertyDirtyTracking"), TEXT("0"));
	}
};

static constexpr int32 GetExpectedEnsureCount(int32 ReportedMemberCount)
{
	return DO_ENSURE ? ReportedMemberCount : 0;
}

template<typename T>
static T* CreateAndReplicate(FTestPushModelFixture& Fixture, T*& OutClientObject)
{
	T* ServerObject = Fixture.GetServer()->CreateObject<T>();
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());
	OutClientObject = Fixture.GetClientObject<T>(ServerObject);
	UE_NET_ASSERT_NE(OutClientObject, nullptr);
	return ServerObject;
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ValidationDisabledDoesNotReplicateUnmarkedProperty)
{
	SetConsoleVariable(TEXT("net.Iris.Poll.ValidatePushModel"), TEXT("0"));

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->IntA = 1;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 0);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);
}

static void RunUnmarkedPropertyIsReportedAndReplicatedTest(FTestPushModelFixture& Fixture)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(Fixture, ClientObject);

	ServerObject->IntA = 1;
	bool bWasQuantized = false;
	Fixture.UpdateAndSendWithProbe([&Fixture, ServerObject, &bWasQuantized]()
	{
		bWasQuantized = Fixture.IsDirtyObjectToQuantize(ServerObject);
	});

	UE_NET_ASSERT_TRUE(bWasQuantized);
	UE_NET_ASSERT_EQ(ClientObject->IntA, 1);
	UE_NET_ASSERT_EQ(Fixture.GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_PUSHMODEL(FTestPushModelValidationFixture, UnmarkedPropertyIsReportedAndReplicated, RunUnmarkedPropertyIsReportedAndReplicatedTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelValidationParallelFixture, UnmarkedPropertyIsReportedAndReplicated, RunUnmarkedPropertyIsReportedAndReplicatedTest)

static void RunValidationStatsTest(FTestPushModelFixture& Fixture)
{
	// Small chunks spread the objects over all poll tasks when running in parallel.
	Fixture.SetConsoleVariable(TEXT("net.Iris.NumPollingTasks"), TEXT("4"));
	Fixture.SetConsoleVariable(TEXT("net.Iris.NumWordsToInterleave"), TEXT("1"));

	constexpr uint32 ObjectCount = 256U;
	TArray<UTestPushModelObject*> ServerObjects;
	for (uint32 ObjectIt = 0U; ObjectIt < ObjectCount; ++ObjectIt)
	{
		ServerObjects.Add(Fixture.GetServer()->CreateObject<UTestPushModelObject>());
	}
	UE_NET_ASSERT_TRUE(Fixture.UpdateAndSendUntilIdle());

	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	// Modified after the regular poll so that only the poller under test finds it. Quantization has already run so the repaired value is not replicated.
	UTestPushModelObject* ModifiedServerObject = ServerObjects[ObjectCount / 2U];
	FObjectPoller::FPreUpdateAndPollStats Stats;
	Fixture.UpdateAndSendWithProbe([&Fixture, &Stats, ModifiedServerObject]()
	{
		ModifiedServerObject->IntA = 1;
		Stats = Fixture.PollObjects(Fixture.GetNetRefHandleManager().GetPolledObjectsInternalIndices());
	});

	UE_NET_ASSERT_EQ(Stats.PolledObjectCount, 0U);
	UE_NET_ASSERT_EQ(Stats.SkippedObjectCount, ObjectCount);
	UE_NET_ASSERT_EQ(Stats.PushModelValidatedObjectCount, ObjectCount);
	UE_NET_ASSERT_EQ(Stats.PushModelRepairedObjectCount, 1U);
	UE_NET_ASSERT_EQ(Fixture.GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_PUSHMODEL(FTestPushModelValidationFixture, ValidationStatsCountValidatedAndRepairedObjects, RunValidationStatsTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelValidationParallelFixture, ValidationStatsCountValidatedAndRepairedObjects, RunValidationStatsTest)

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, MarkedPropertyIsNotReported)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->SetIntA(2);
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 2);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);

	// Marking another member dirty must not hide an unmarked modification.
	ServerObject->SetIntA(3);
	ServerObject->IntB = 3;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 3);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 3);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, ObjectLevelDirtyDoesNotPreventReport)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->IntA = 4;
	GetServer()->ReplicationSystem->ForceNetUpdate(ServerObject->NetRefHandle);
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 4);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedPropertyIsReportedOncePerMember)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ServerObjectA = GetServer()->CreateObject<UTestPushModelObject>();
	UTestPushModelObject* ServerObjectB = GetServer()->CreateObject<UTestPushModelObject>();
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	const UTestPushModelObject* ClientObjectA = GetClientObject<UTestPushModelObject>(ServerObjectA);
	const UTestPushModelObject* ClientObjectB = GetClientObject<UTestPushModelObject>(ServerObjectB);
	UE_NET_ASSERT_NE(ClientObjectA, nullptr);
	UE_NET_ASSERT_NE(ClientObjectB, nullptr);

	ServerObjectA->IntA = 1;
	ServerObjectB->IntA = 2;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObjectA->IntA, 1);
	UE_NET_ASSERT_EQ(ClientObjectB->IntA, 2);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));

	// Already reported members are still replicated.
	ServerObjectA->IntA = 3;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObjectA->IntA, 3);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));

	ServerObjectA->IntB = 4;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObjectA->IntB, 4);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 2);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(2));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, InitialOnlyPropertyIsNotReported)
{
	FTestEnsureScope EnsureScope;

	UTestPushModelConditionalsObject* ClientObject = nullptr;
	UTestPushModelConditionalsObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->InitialOnlyInt = 7;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->InitialOnlyInt, 0);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedInitialOrOwnerPropertyIsReportedAndReplicated)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelConditionalsObject* ServerObject = GetServer()->CreateObject<UTestPushModelConditionalsObject>();
	GetServer()->ReplicationSystem->SetOwningNetConnection(GetHandle(ServerObject), GetClient()->ConnectionIdOnServer);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	const UTestPushModelConditionalsObject* ClientObject = GetClientObject<UTestPushModelConditionalsObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	ServerObject->InitialOrOwnerInt = 7;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->InitialOrOwnerInt, 7);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedPropertyOnPushBasedComponentIsReportedAndReplicated)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestReplicatedIrisObject* ServerObject = GetServer()->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1});
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	const UTestReplicatedIrisObject* ClientObject = GetClientObject<UTestReplicatedIrisObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = ServerObject->ObjectReferenceComponents[0].Get();
	const UTestReplicatedIrisPushModelComponentWithObjectReference* ClientComponent = ClientObject->ObjectReferenceComponents[0].Get();

	ServerObject->IntA = 8;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 8);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);

	ServerComponent->IntA = 8;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientComponent->IntA, 8);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedPropertyInMixedStateIsReportedAndReplicated)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelMixedObject* ClientObject = nullptr;
	UTestPushModelMixedObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->NonPushInt = 1;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->NonPushInt, 1);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);

	ServerObject->PushInt = 2;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->PushInt, 2);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedArrayPropertyIsReportedAndReplicated)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->IntArray = {1, 2};
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntArray.Num(), 2);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[1], 2);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);

	ServerObject->IntArray[1] = 3;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntArray[0], 1);
	UE_NET_ASSERT_EQ(ClientObject->IntArray[1], 3);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedStaticArrayElementsAreReportedPerElement)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->SetStaticArrayElement(0, static_cast<int8>(5));
	ServerObject->StaticArray[2] = static_cast<int8>(6);
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->StaticArray[0], static_cast<int8>(5));
	UE_NET_ASSERT_EQ(ClientObject->StaticArray[2], static_cast<int8>(6));
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);

	ServerObject->StaticArray[3] = static_cast<int8>(9);
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->StaticArray[3], static_cast<int8>(9));
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 2);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(2));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedStructMemberIsReportedAndReplicated)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->StructA.IntValue = 5;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->StructA.IntValue, 5);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedObjectReferenceIsReportedAndReplicated)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestReplicatedIrisObject* ReferencedObject = GetServer()->CreateObject();
	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	const UObject* ClientReferencedObject = GetClientInstance(ReferencedObject);
	UE_NET_ASSERT_NE(ClientReferencedObject, nullptr);

	ServerObject->RawObjectRef = ReferencedObject;
	UpdateAndSend();

	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef == ClientReferencedObject);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnchangedNaNPropertyIsNotReported)
{
	FTestEnsureScope EnsureScope;

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->SetColorA(FLinearColor(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f));
	UpdateAndSend();

	UE_NET_ASSERT_TRUE(FMath::IsNaN(ClientObject->ColorA.R));

	UpdateAndSend();

	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, DisabledCustomConditionIsNotReported)
{
	FTestEnsureScope EnsureScope;

	UTestPushModelConditionalsObject* ClientObject = nullptr;
	UTestPushModelConditionalsObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->SetCustomIntConditionActive(false);
	UpdateAndSend();

	ServerObject->CustomInt = 5;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->CustomInt, 0);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);

	ServerObject->SetCustomIntConditionActive(true);
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->CustomInt, 5);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), 0);
}

static void DestroyAndCollectGarbage(FTestPushModelFixture& Fixture, UReplicatedTestObject* ReferencedObject)
{
	Fixture.GetServer()->DestroyObject(ReferencedObject);
	FTestPushModelFixture::CollectGarbageNow();
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, GarbageCollectedReferenceOnPushBasedComponentIsNotReported)
{
	FGarbageEliminationScope GarbageEliminationScope;
	FTestEnsureScope EnsureScope;

	UTestReplicatedIrisObject* ReferencedObject = GetServer()->CreateObject();
	UTestReplicatedIrisObject* ServerObject = GetServer()->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1});
	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = ServerObject->ObjectReferenceComponents[0].Get();
	ServerComponent->RawObjectPtrRef = ReferencedObject;
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	DestroyAndCollectGarbage(*this, ReferencedObject);
	UE_NET_ASSERT_TRUE(ServerComponent->RawObjectPtrRef == nullptr);

	UpdateAndSend();

	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, GarbageCollectedReferenceOnDirtyPushBasedComponentIsNotReported)
{
	FGarbageEliminationScope GarbageEliminationScope;
	FTestEnsureScope EnsureScope;

	UTestReplicatedIrisObject* ReferencedObject = GetServer()->CreateObject();
	UTestReplicatedIrisObject* ServerObject = GetServer()->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1});
	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = ServerObject->ObjectReferenceComponents[0].Get();
	ServerComponent->RawObjectPtrRef = ReferencedObject;
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	DestroyAndCollectGarbage(*this, ReferencedObject);
	UE_NET_ASSERT_TRUE(ServerComponent->RawObjectPtrRef == nullptr);

	ServerComponent->ModifyIntA();
	UpdateAndSend();

	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, GarbageCollectedReferenceOnFullyPushBasedObjectIsNotReported)
{
	FGarbageEliminationScope GarbageEliminationScope;
	FTestEnsureScope EnsureScope;

	UTestReplicatedIrisObject* ReferencedObject = GetServer()->CreateObject();
	// Keep the client instance alive so that only replication can clear the client reference.
	ReferencedObject->bDisableMarkAsGarbage = true;
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	ServerObject->SetRawObjectRef(ReferencedObject);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef != nullptr);

	DestroyAndCollectGarbage(*this, ReferencedObject);
	UE_NET_ASSERT_TRUE(ServerObject->RawObjectRef == nullptr);

	UpdateAndSend();

	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef == nullptr);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), 0);
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, UnmarkedPropertyIsReportedAfterGarbageCollection)
{
	FGarbageEliminationScope GarbageEliminationScope;
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestReplicatedIrisObject* ReferencedObject = GetServer()->CreateObject();
	// Keep the client instance alive so that only replication can clear the client reference.
	ReferencedObject->bDisableMarkAsGarbage = true;
	UTestPushModelObject* ServerObject = GetServer()->CreateObject<UTestPushModelObject>();
	ServerObject->SetRawObjectRef(ReferencedObject);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);
	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef != nullptr);

	DestroyAndCollectGarbage(*this, ReferencedObject);
	ServerObject->IntA = 12;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 12);
	UE_NET_ASSERT_TRUE(ClientObject->RawObjectRef == nullptr);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationNoPerPropertyDirtyTrackingFixture, UnmarkedPropertyIsReportedWithoutPerPropertyDirtyTracking)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	ServerObject->IntA = 9;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 9);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);

	// Dirty objects are fully polled without per property dirty tracking.
	ServerObject->SetIntA(10);
	ServerObject->IntB = 10;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 10);
	UE_NET_ASSERT_EQ(ClientObject->IntB, 10);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationNoPerPropertyDirtyTrackingFixture, UnmarkedPropertyOnPushBasedComponentIsReportedWithoutPerPropertyDirtyTracking)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestReplicatedIrisObject* ServerObject = GetServer()->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1});
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	const UTestReplicatedIrisObject* ClientObject = GetClientObject<UTestReplicatedIrisObject>(ServerObject);
	UE_NET_ASSERT_NE(ClientObject, nullptr);

	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = ServerObject->ObjectReferenceComponents[0].Get();
	const UTestReplicatedIrisPushModelComponentWithObjectReference* ClientComponent = ClientObject->ObjectReferenceComponents[0].Get();

	ServerComponent->IntA = 8;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientComponent->IntA, 8);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationFixture, DormantObjectIsValidatedWhenFlushed)
{
	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	UTestPushModelObject* ClientObject = nullptr;
	UTestPushModelObject* ServerObject = CreateAndReplicate(*this, ClientObject);

	GetServer()->GetReplicationBridge()->SetObjectWantsToBeDormant(ServerObject->NetRefHandle, true);
	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	ServerObject->IntA = 11;
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 0);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 0);

	GetServer()->GetReplicationBridge()->NetFlushDormantObject(ServerObject->NetRefHandle);
	UpdateAndSend();

	UE_NET_ASSERT_EQ(ClientObject->IntA, 11);
	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 1);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(1));
}

UE_NET_TEST_FIXTURE(FTestPushModelValidationParallelFixture, UnmarkedPropertiesAreReportedOnceWithParallelPolling)
{
	// Small chunks spread the objects over all poll tasks.
	constexpr uint32 NumPollingTasks = 4U;
	SetConsoleVariable(TEXT("net.Iris.NumPollingTasks"), TEXT("4"));
	SetConsoleVariable(TEXT("net.Iris.NumWordsToInterleave"), TEXT("1"));

	UE_NET_ASSERT_TRUE(GetServer()->GetReplicationSystem()->GetReplicationSystemInternal()->AreParallelTasksAllowed());
	UE_NET_ASSERT_GT(GetNetRefHandleManager().GetAssignedInternalIndicesView().GetNumBits(), NumPollingTasks * FNetBitArray::WordBitCount);

	constexpr int32 PushBasedObjectCount = 256;
	constexpr int32 ComponentObjectCount = 64;

	TArray<UTestPushModelObject*> ServerPushBasedObjects;
	for (int32 ObjectIt = 0; ObjectIt < PushBasedObjectCount; ++ObjectIt)
	{
		ServerPushBasedObjects.Add(GetServer()->CreateObject<UTestPushModelObject>());
	}

	TArray<UTestReplicatedIrisObject*> ServerComponentObjects;
	for (int32 ObjectIt = 0; ObjectIt < ComponentObjectCount; ++ObjectIt)
	{
		ServerComponentObjects.Add(GetServer()->CreateObject(UTestReplicatedIrisObject::FComponents{.ObjectReferenceComponentCount = 1}));
	}

	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	FTestEnsureScope EnsureScope;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Error);

	for (int32 ObjectIt = 0; ObjectIt < PushBasedObjectCount; ++ObjectIt)
	{
		ServerPushBasedObjects[ObjectIt]->IntA = ObjectIt + 1;
	}

	for (int32 ObjectIt = 0; ObjectIt < ComponentObjectCount; ++ObjectIt)
	{
		ServerComponentObjects[ObjectIt]->ObjectReferenceComponents[0]->IntA = ObjectIt + 1;
	}

	UE_NET_ASSERT_TRUE(UpdateAndSendUntilIdle());

	UE_NET_ASSERT_EQ(GetPushModelValidationReportedMemberCount(), 2);
	UE_NET_ASSERT_EQ(EnsureScope.GetCount(), GetExpectedEnsureCount(2));

	for (int32 ObjectIt = 0; ObjectIt < PushBasedObjectCount; ++ObjectIt)
	{
		const UTestPushModelObject* ClientObject = GetClientObject<UTestPushModelObject>(ServerPushBasedObjects[ObjectIt]);
		UE_NET_ASSERT_NE(ClientObject, nullptr);
		UE_NET_ASSERT_EQ(ClientObject->IntA, ObjectIt + 1);
	}

	for (int32 ObjectIt = 0; ObjectIt < ComponentObjectCount; ++ObjectIt)
	{
		const UTestReplicatedIrisObject* ClientObject = GetClientObject<UTestReplicatedIrisObject>(ServerComponentObjects[ObjectIt]);
		UE_NET_ASSERT_NE(ClientObject, nullptr);
		UE_NET_ASSERT_EQ(ClientObject->ObjectReferenceComponents[0]->IntA, ObjectIt + 1);
	}
}

}

#endif
