// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Casts.h"

#if UE_NET_WITH_LOW_LEVEL_TESTS && WITH_PUSH_MODEL

namespace UE::Net::Private
{

enum class EObjectReferenceHolderType : uint8
{
	/** Push based component on a root object that is not push based. */
	Component,
	/** Object where all members are push based. */
	FullyPush,
	/** Object with a single state mixing push based and non push based members. */
	Mixed,
};

enum class EObjectReferenceMemberType : uint8
{
	Raw,
	Weak,
	/** Object reference inside a struct member. Only supported by FullyPush. */
	StructMember,
};

/** Server object with one push based object reference member, with accessors for the server, client and polled reference. */
class FObjectReferenceTestHolder
{
public:
	FObjectReferenceTestHolder(FTestPushModelFixture& InFixture, EObjectReferenceHolderType InHolderType, EObjectReferenceMemberType InMemberType = EObjectReferenceMemberType::Raw, const UObjectReplicationBridge::FRootObjectReplicationParams* Params = nullptr)
	: Fixture(InFixture)
	, HolderType(InHolderType)
	, MemberType(InMemberType)
	{
		check(MemberType != EObjectReferenceMemberType::StructMember || HolderType == EObjectReferenceHolderType::FullyPush);
		check(MemberType == EObjectReferenceMemberType::Raw || HolderType != EObjectReferenceHolderType::Mixed);

		FReplicationSystemTestServer* Server = Fixture.GetServer();
		switch (HolderType)
		{
			case EObjectReferenceHolderType::Component:
			{
				UTestReplicatedIrisObject::FComponents Components;
				Components.ObjectReferenceComponentCount = 1U;
				UTestReplicatedIrisObject* RootObject = (Params != nullptr) ? Server->CreateObject(*Params, &Components) : Server->CreateObject(Components);
				ServerComponent = RootObject->ObjectReferenceComponents[0].Get();
				ServerObject = RootObject;
				break;
			}
			case EObjectReferenceHolderType::FullyPush:
			{
				FullyPushObject = (Params != nullptr) ? Server->CreateObjectWithParams<UTestPushModelObject>(*Params) : Server->CreateObject<UTestPushModelObject>();
				ServerObject = FullyPushObject;
				break;
			}
			case EObjectReferenceHolderType::Mixed:
			{
				MixedObject = (Params != nullptr) ? Server->CreateObjectWithParams<UTestPushModelMixedObject>(*Params) : Server->CreateObject<UTestPushModelMixedObject>();
				ServerObject = MixedObject;
				break;
			}
		}
	}

	UReplicatedTestObject* GetServerObject() const
	{
		return ServerObject;
	}

	FNetRefHandle GetHandle() const
	{
		return ServerObject->NetRefHandle;
	}

	bool HasClientObject() const
	{
		const UObject* ClientObject = Fixture.GetClientInstance(ServerObject);
		if (HolderType == EObjectReferenceHolderType::Component)
		{
			return GetComponent(ClientObject) != nullptr;
		}

		return ClientObject != nullptr;
	}

	void SetReferenceWithoutMarking(UObject* Target)
	{
		switch (HolderType)
		{
			case EObjectReferenceHolderType::Component:
			{
				if (MemberType == EObjectReferenceMemberType::Weak)
				{
					ServerComponent->WeakObjectPtrObjectRef = Target;
				}
				else
				{
					ServerComponent->RawObjectPtrRef = Target;
				}
				break;
			}
			case EObjectReferenceHolderType::FullyPush:
			{
				if (MemberType == EObjectReferenceMemberType::Weak)
				{
					FullyPushObject->WeakObjectRef = Target;
				}
				else if (MemberType == EObjectReferenceMemberType::StructMember)
				{
					FullyPushObject->StructA.ObjectRef = Target;
				}
				else
				{
					FullyPushObject->RawObjectRef = Target;
				}
				break;
			}
			case EObjectReferenceHolderType::Mixed:
			{
				MixedObject->PushObjectRef = Target;
				break;
			}
		}
	}

	void SetReferenceAndMarkDirty(UObject* Target)
	{
		SetReferenceWithoutMarking(Target);

		switch (HolderType)
		{
			case EObjectReferenceHolderType::Component:
			{
				if (MemberType == EObjectReferenceMemberType::Weak)
				{
					FTestPushModelFixture::MarkComponentWeakObjectRefDirty(ServerComponent);
				}
				else
				{
					FTestPushModelFixture::MarkComponentRawObjectRefDirty(ServerComponent);
				}
				break;
			}
			case EObjectReferenceHolderType::FullyPush:
			{
				if (MemberType == EObjectReferenceMemberType::Weak)
				{
					FullyPushObject->MarkWeakObjectRefDirty();
				}
				else if (MemberType == EObjectReferenceMemberType::StructMember)
				{
					FullyPushObject->MarkStructADirty();
				}
				else
				{
					FullyPushObject->MarkRawObjectRefDirty();
				}
				break;
			}
			case EObjectReferenceHolderType::Mixed:
			{
				MixedObject->MarkPushObjectRefDirty();
				break;
			}
		}
	}

	/** Modifies and marks dirty a push based int member of the same state as the reference. Returns the new value. */
	int32 ModifyOtherMemberAndMarkDirty()
	{
		switch (HolderType)
		{
			case EObjectReferenceHolderType::Component:
			{
				ServerComponent->ModifyIntA();
				break;
			}
			case EObjectReferenceHolderType::FullyPush:
			{
				FullyPushObject->SetIntA(FullyPushObject->IntA + 1);
				break;
			}
			case EObjectReferenceHolderType::Mixed:
			{
				MixedObject->SetPushInt(MixedObject->PushInt + 1);
				break;
			}
		}

		return GetOtherMemberValue(ServerObject);
	}

	int32 GetClientOtherMemberValue() const
	{
		return GetOtherMemberValue(Fixture.GetClientInstance(ServerObject));
	}

	UObject* GetServerReference() const
	{
		return GetReference(ServerObject);
	}

	UObject* GetClientReference() const
	{
		return GetReference(Fixture.GetClientInstance(ServerObject));
	}

	/** Reads the raw reference from the polled state. Returns false if the member was not found. */
	bool GetPolledReference(UObject*& OutTarget) const
	{
		check(MemberType == EObjectReferenceMemberType::Raw);

		switch (HolderType)
		{
			case EObjectReferenceHolderType::Component:
			{
				return Fixture.GetPolledValue(ServerObject, ServerComponent, TEXT("RawObjectPtrRef"), OutTarget);
			}
			case EObjectReferenceHolderType::FullyPush:
			{
				return Fixture.GetPolledValue(ServerObject, ServerObject, TEXT("RawObjectRef"), OutTarget);
			}
			case EObjectReferenceHolderType::Mixed:
			{
				return Fixture.GetPolledValue(ServerObject, ServerObject, TEXT("PushObjectRef"), OutTarget);
			}
		}

		return false;
	}

private:
	static const UTestReplicatedIrisPushModelComponentWithObjectReference* GetComponent(const UObject* Instance)
	{
		const UTestReplicatedIrisObject* RootObject = Cast<UTestReplicatedIrisObject>(Instance);
		if (RootObject == nullptr || RootObject->ObjectReferenceComponents.Num() != 1)
		{
			return nullptr;
		}

		return RootObject->ObjectReferenceComponents[0].Get();
	}

	UObject* GetReference(const UObject* Instance) const
	{
		switch (HolderType)
		{
			case EObjectReferenceHolderType::Component:
			{
				const UTestReplicatedIrisPushModelComponentWithObjectReference* Component = GetComponent(Instance);
				if (Component == nullptr)
				{
					return nullptr;
				}

				return (MemberType == EObjectReferenceMemberType::Weak) ? Component->WeakObjectPtrObjectRef.Get() : Component->RawObjectPtrRef.Get();
			}
			case EObjectReferenceHolderType::FullyPush:
			{
				const UTestPushModelObject* Object = Cast<UTestPushModelObject>(Instance);
				if (Object == nullptr)
				{
					return nullptr;
				}

				if (MemberType == EObjectReferenceMemberType::Weak)
				{
					return Object->WeakObjectRef.Get();
				}

				if (MemberType == EObjectReferenceMemberType::StructMember)
				{
					return Object->StructA.ObjectRef.Get();
				}

				return Object->RawObjectRef.Get();
			}
			case EObjectReferenceHolderType::Mixed:
			{
				const UTestPushModelMixedObject* Object = Cast<UTestPushModelMixedObject>(Instance);
				return (Object != nullptr) ? Object->PushObjectRef.Get() : nullptr;
			}
		}

		return nullptr;
	}

	int32 GetOtherMemberValue(const UObject* Instance) const
	{
		switch (HolderType)
		{
			case EObjectReferenceHolderType::Component:
			{
				const UTestReplicatedIrisPushModelComponentWithObjectReference* Component = GetComponent(Instance);
				return (Component != nullptr) ? Component->IntA : -1;
			}
			case EObjectReferenceHolderType::FullyPush:
			{
				const UTestPushModelObject* Object = Cast<UTestPushModelObject>(Instance);
				return (Object != nullptr) ? Object->IntA : -1;
			}
			case EObjectReferenceHolderType::Mixed:
			{
				const UTestPushModelMixedObject* Object = Cast<UTestPushModelMixedObject>(Instance);
				return (Object != nullptr) ? Object->PushInt : -1;
			}
		}

		return -1;
	}

	FTestPushModelFixture& Fixture;
	UReplicatedTestObject* ServerObject = nullptr;
	UTestReplicatedIrisPushModelComponentWithObjectReference* ServerComponent = nullptr;
	UTestPushModelObject* FullyPushObject = nullptr;
	UTestPushModelMixedObject* MixedObject = nullptr;
	EObjectReferenceHolderType HolderType;
	EObjectReferenceMemberType MemberType;
};

/** Marks the reference to Target dirty, replicates and verifies that the client references the client instance of Target. */
static void ReplicateObjectReferenceToClient(FTestPushModelFixture& Fixture, FObjectReferenceTestHolder& Holder, UObject* Target)
{
	Holder.SetReferenceAndMarkDirty(Target);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_TRUE(Holder.HasClientObject());

	UObject* ClientTarget = Fixture.GetClientInstance(Target);
	UE_NET_ASSERT_TRUE(ClientTarget != nullptr);
	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == ClientTarget);
}

/** Assigns NewTarget without marking it dirty and verifies that the client still references PreviousTarget. */
static void SwapObjectReferenceWithoutMarking(FTestPushModelFixture& Fixture, FObjectReferenceTestHolder& Holder, UObject* PreviousTarget, UObject* NewTarget)
{
	Holder.SetReferenceWithoutMarking(NewTarget);
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == Fixture.GetClientInstance(PreviousTarget));
}

/** Collects garbage and verifies that the unmarked reference to NewTarget is replicated in the next update. */
static void CollectGarbageAndVerifyObjectReferenceRefreshed(FTestPushModelFixture& Fixture, FObjectReferenceTestHolder& Holder, UObject* NewTarget, bool bMarkOtherMemberDirty)
{
	const int32 ExpectedOtherMemberValue = bMarkOtherMemberDirty ? Holder.ModifyOtherMemberAndMarkDirty() : Holder.GetClientOtherMemberValue();
	FTestPushModelFixture::CollectGarbageNow();

	bool bWasQuantized = false;
	Fixture.UpdateAndSendWithProbe([&Fixture, &Holder, &bWasQuantized]()
	{
		bWasQuantized = Fixture.IsDirtyObjectToQuantize(Holder.GetServerObject());
	});

	UE_NET_ASSERT_TRUE(bWasQuantized);
	UE_NET_ASSERT_EQ(Holder.GetClientOtherMemberValue(), ExpectedOtherMemberValue);
	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == Fixture.GetClientInstance(NewTarget));
}

static void RunObjectReferenceRefreshedAfterGCTest(FTestPushModelFixture& Fixture, EObjectReferenceHolderType HolderType, EObjectReferenceMemberType MemberType, bool bMarkOtherMemberDirty)
{
	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();
	FObjectReferenceTestHolder Holder(Fixture, HolderType, MemberType);

	ReplicateObjectReferenceToClient(Fixture, Holder, RefA);
	SwapObjectReferenceWithoutMarking(Fixture, Holder, RefA, RefB);
	CollectGarbageAndVerifyObjectReferenceRefreshed(Fixture, Holder, RefB, bMarkOtherMemberDirty);
}

// Component on a root object that is not push based

static void RunObjectReferenceRefreshedAfterGCForComponentTest(FTestPushModelFixture& Fixture)
{
	RunObjectReferenceRefreshedAfterGCTest(Fixture, EObjectReferenceHolderType::Component, EObjectReferenceMemberType::Raw, false);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, ObjectReferenceRefreshedAfterGCForComponent, RunObjectReferenceRefreshedAfterGCForComponentTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, ObjectReferenceRefreshedAfterGCForComponent, RunObjectReferenceRefreshedAfterGCForComponentTest)

static void RunObjectReferenceRefreshedAfterGCForComponentWithDirtyMemberTest(FTestPushModelFixture& Fixture)
{
	RunObjectReferenceRefreshedAfterGCTest(Fixture, EObjectReferenceHolderType::Component, EObjectReferenceMemberType::Raw, true);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, ObjectReferenceRefreshedAfterGCForComponentWithDirtyMember, RunObjectReferenceRefreshedAfterGCForComponentWithDirtyMemberTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, ObjectReferenceRefreshedAfterGCForComponentWithDirtyMember, RunObjectReferenceRefreshedAfterGCForComponentWithDirtyMemberTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPerPropertyDirtyTrackingFixture, ObjectReferenceRefreshedAfterGCForComponentWithDirtyMember, RunObjectReferenceRefreshedAfterGCForComponentWithDirtyMemberTest)

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceRefreshedAfterGCForComponentWithDirtyMemberAndVerboseProfiling)
{
	SetConsoleVariable(TEXT("net.Iris.Poll.EnableVerboseProfiling"), TEXT("1"));
	RunObjectReferenceRefreshedAfterGCForComponentWithDirtyMemberTest(*this);
}

// Fully push based object

static void RunObjectReferenceRefreshedAfterGCForFullyPushObjectTest(FTestPushModelFixture& Fixture)
{
	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();
	FObjectReferenceTestHolder Holder(Fixture, EObjectReferenceHolderType::FullyPush);

	ReplicateObjectReferenceToClient(Fixture, Holder, RefA);
	SwapObjectReferenceWithoutMarking(Fixture, Holder, RefA, RefB);
	CollectGarbageAndVerifyObjectReferenceRefreshed(Fixture, Holder, RefB, false);

	const int32 ExpectedIntA = Holder.ModifyOtherMemberAndMarkDirty();
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_EQ(Holder.GetClientOtherMemberValue(), ExpectedIntA);
	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == Fixture.GetClientInstance(RefB));
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, ObjectReferenceRefreshedAfterGCForFullyPushObject, RunObjectReferenceRefreshedAfterGCForFullyPushObjectTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, ObjectReferenceRefreshedAfterGCForFullyPushObject, RunObjectReferenceRefreshedAfterGCForFullyPushObjectTest)

static void RunObjectReferenceRefreshedAfterGCForFullyPushObjectWithDirtyMemberTest(FTestPushModelFixture& Fixture)
{
	RunObjectReferenceRefreshedAfterGCTest(Fixture, EObjectReferenceHolderType::FullyPush, EObjectReferenceMemberType::Raw, true);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, ObjectReferenceRefreshedAfterGCForFullyPushObjectWithDirtyMember, RunObjectReferenceRefreshedAfterGCForFullyPushObjectWithDirtyMemberTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, ObjectReferenceRefreshedAfterGCForFullyPushObjectWithDirtyMember, RunObjectReferenceRefreshedAfterGCForFullyPushObjectWithDirtyMemberTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelNoPerPropertyDirtyTrackingFixture, ObjectReferenceRefreshedAfterGCForFullyPushObjectWithDirtyMember, RunObjectReferenceRefreshedAfterGCForFullyPushObjectWithDirtyMemberTest)

// Single state mixing push based and non push based members

static void RunObjectReferenceMixedObjectRefreshedAfterGCTest(FTestPushModelFixture& Fixture, bool bMarkOtherMemberDirty)
{
	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();
	FObjectReferenceTestHolder Holder(Fixture, EObjectReferenceHolderType::Mixed);
	UTestPushModelMixedObject* ServerObject = CastChecked<UTestPushModelMixedObject>(Holder.GetServerObject());

	ServerObject->NonPushObjectRef = RefA;
	ReplicateObjectReferenceToClient(Fixture, Holder, RefA);

	const UTestPushModelMixedObject* ClientObject = Fixture.GetClientObject<UTestPushModelMixedObject>(ServerObject);
	UE_NET_ASSERT_TRUE(ClientObject != nullptr);
	UE_NET_ASSERT_TRUE(ClientObject->NonPushObjectRef.Get() == Fixture.GetClientInstance(RefA));

	ServerObject->NonPushObjectRef = RefB;
	SwapObjectReferenceWithoutMarking(Fixture, Holder, RefA, RefB);
	UE_NET_ASSERT_TRUE(ClientObject->NonPushObjectRef.Get() == Fixture.GetClientInstance(RefB));

	CollectGarbageAndVerifyObjectReferenceRefreshed(Fixture, Holder, RefB, bMarkOtherMemberDirty);
}

static void RunObjectReferenceRefreshedAfterGCForMixedObjectTest(FTestPushModelFixture& Fixture)
{
	RunObjectReferenceMixedObjectRefreshedAfterGCTest(Fixture, false);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, ObjectReferenceRefreshedAfterGCForMixedObject, RunObjectReferenceRefreshedAfterGCForMixedObjectTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, ObjectReferenceRefreshedAfterGCForMixedObject, RunObjectReferenceRefreshedAfterGCForMixedObjectTest)

static void RunObjectReferenceRefreshedAfterGCForMixedObjectWithDirtyMemberTest(FTestPushModelFixture& Fixture)
{
	RunObjectReferenceMixedObjectRefreshedAfterGCTest(Fixture, true);
}

UE_NET_TEST_PUSHMODEL(FTestPushModelFixture, ObjectReferenceRefreshedAfterGCForMixedObjectWithDirtyMember, RunObjectReferenceRefreshedAfterGCForMixedObjectWithDirtyMemberTest)
UE_NET_TEST_PUSHMODEL(FTestPushModelParallelFixture, ObjectReferenceRefreshedAfterGCForMixedObjectWithDirtyMember, RunObjectReferenceRefreshedAfterGCForMixedObjectWithDirtyMemberTest)

// Reference to a destroyed object

static void RunObjectReferenceToDestroyedObjectNulledOnClientTest(FTestPushModelFixture& Fixture, EObjectReferenceHolderType HolderType, bool bMarkOtherMemberDirty)
{
	FGarbageEliminationScope GarbageEliminationScope;

	UTestReplicatedIrisObject* Target = Fixture.GetServer()->CreateObject();
	// Keep the client instance alive so that only replication can clear the client reference.
	Target->bDisableMarkAsGarbage = true;
	FObjectReferenceTestHolder Holder(Fixture, HolderType);

	ReplicateObjectReferenceToClient(Fixture, Holder, Target);

	Fixture.GetServer()->DestroyObject(Target);
	if (bMarkOtherMemberDirty)
	{
		Holder.ModifyOtherMemberAndMarkDirty();
	}
	FTestPushModelFixture::CollectGarbageNow();
	Fixture.UpdateAndSend();

	UE_NET_ASSERT_TRUE(Holder.GetServerReference() == nullptr);

	UObject* PolledReference = nullptr;
	UE_NET_ASSERT_TRUE(Holder.GetPolledReference(PolledReference));
	UE_NET_ASSERT_TRUE(PolledReference == nullptr);

	UE_NET_ASSERT_TRUE(Holder.HasClientObject());
	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == nullptr);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceToDestroyedObjectNulledOnClientForComponent)
{
	RunObjectReferenceToDestroyedObjectNulledOnClientTest(*this, EObjectReferenceHolderType::Component, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceToDestroyedObjectNulledOnClientForComponentWithDirtyMember)
{
	RunObjectReferenceToDestroyedObjectNulledOnClientTest(*this, EObjectReferenceHolderType::Component, true);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceToDestroyedObjectNulledOnClientForFullyPushObject)
{
	RunObjectReferenceToDestroyedObjectNulledOnClientTest(*this, EObjectReferenceHolderType::FullyPush, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceToDestroyedObjectNulledOnClientForFullyPushObjectWithDirtyMember)
{
	RunObjectReferenceToDestroyedObjectNulledOnClientTest(*this, EObjectReferenceHolderType::FullyPush, true);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceToDestroyedObjectNulledOnClientForMixedObject)
{
	RunObjectReferenceToDestroyedObjectNulledOnClientTest(*this, EObjectReferenceHolderType::Mixed, false);
}

// Weak references and references inside structs

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceWeakRefreshedAfterGCForComponent)
{
	RunObjectReferenceRefreshedAfterGCTest(*this, EObjectReferenceHolderType::Component, EObjectReferenceMemberType::Weak, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceWeakRefreshedAfterGCForFullyPushObject)
{
	RunObjectReferenceRefreshedAfterGCTest(*this, EObjectReferenceHolderType::FullyPush, EObjectReferenceMemberType::Weak, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceWeakRefreshedAfterGCForFullyPushObjectWithDirtyMember)
{
	RunObjectReferenceRefreshedAfterGCTest(*this, EObjectReferenceHolderType::FullyPush, EObjectReferenceMemberType::Weak, true);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceInStructRefreshedAfterGCForFullyPushObject)
{
	RunObjectReferenceRefreshedAfterGCTest(*this, EObjectReferenceHolderType::FullyPush, EObjectReferenceMemberType::StructMember, false);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceInStructRefreshedAfterGCForFullyPushObjectWithDirtyMember)
{
	RunObjectReferenceRefreshedAfterGCTest(*this, EObjectReferenceHolderType::FullyPush, EObjectReferenceMemberType::StructMember, true);
}

// One-shot refresh

static void RunObjectReferenceGCRefreshIsOneShotTest(FTestPushModelFixture& Fixture, EObjectReferenceHolderType HolderType)
{
	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();
	FObjectReferenceTestHolder Holder(Fixture, HolderType);

	ReplicateObjectReferenceToClient(Fixture, Holder, RefA);
	SwapObjectReferenceWithoutMarking(Fixture, Holder, RefA, RefB);
	CollectGarbageAndVerifyObjectReferenceRefreshed(Fixture, Holder, RefB, false);

	SwapObjectReferenceWithoutMarking(Fixture, Holder, RefB, RefA);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceGCRefreshIsOneShotForComponent)
{
	RunObjectReferenceGCRefreshIsOneShotTest(*this, EObjectReferenceHolderType::Component);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceGCRefreshIsOneShotForFullyPushObject)
{
	RunObjectReferenceGCRefreshIsOneShotTest(*this, EObjectReferenceHolderType::FullyPush);
}

// Dormancy

static void RunObjectReferenceRefreshedOnDormancyFlushAfterGCTest(FTestPushModelFixture& Fixture, EObjectReferenceHolderType HolderType)
{
	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();
	FObjectReferenceTestHolder Holder(Fixture, HolderType);

	ReplicateObjectReferenceToClient(Fixture, Holder, RefA);

	UReplicatedTestObjectBridge* ServerBridge = Fixture.GetServer()->GetReplicationBridge();
	ServerBridge->SetObjectWantsToBeDormant(Holder.GetHandle(), true);
	Fixture.UpdateAndSend();
	Fixture.UpdateAndSend();

	Holder.SetReferenceWithoutMarking(RefB);
	FTestPushModelFixture::CollectGarbageNow();
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == Fixture.GetClientInstance(RefA));

	ServerBridge->NetFlushDormantObject(Holder.GetHandle());
	Fixture.UpdateAndSend();
	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == Fixture.GetClientInstance(RefB));
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceRefreshedOnDormancyFlushAfterGCForComponent)
{
	RunObjectReferenceRefreshedOnDormancyFlushAfterGCTest(*this, EObjectReferenceHolderType::Component);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceRefreshedOnDormancyFlushAfterGCForFullyPushObject)
{
	RunObjectReferenceRefreshedOnDormancyFlushAfterGCTest(*this, EObjectReferenceHolderType::FullyPush);
}

// Frequency limited polling

/** Sends one update and returns whether the holder was considered for polling in it. */
static bool UpdateAndSendAndCheckObjectReferenceHolderPolled(FTestPushModelFixture& Fixture, const FObjectReferenceTestHolder& Holder)
{
	bool bWasConsideredForPolling = false;
	Fixture.UpdateAndSendWithProbe([&Fixture, &Holder, &bWasConsideredForPolling]()
	{
		bWasConsideredForPolling = Fixture.GetNetRefHandleManager().GetPolledObjectsInternalIndices().GetBit(Fixture.GetInternalIndex(Holder.GetServerObject()));
	});

	return bWasConsideredForPolling;
}

static void RunObjectReferenceRefreshedOnPollFrameAfterGCTest(FTestPushModelFixture& Fixture, EObjectReferenceHolderType HolderType)
{
	constexpr uint32 PollPeriod = 10U;
	UObjectReplicationBridge::FRootObjectReplicationParams Params;
	Params.PollFrequency = Fixture.GetServer()->ConvertPollPeriodIntoFrequency(PollPeriod);

	UTestReplicatedIrisObject* RefA = Fixture.GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = Fixture.GetServer()->CreateObject();
	FObjectReferenceTestHolder Holder(Fixture, HolderType, EObjectReferenceMemberType::Raw, &Params);

	ReplicateObjectReferenceToClient(Fixture, Holder, RefA);

	// Start right after a scheduled poll so that the next one is a full poll period away.
	bool bWasPolled = false;
	for (uint32 FrameIt = 0U; FrameIt <= PollPeriod && !bWasPolled; ++FrameIt)
	{
		bWasPolled = UpdateAndSendAndCheckObjectReferenceHolderPolled(Fixture, Holder);
	}
	UE_NET_ASSERT_TRUE(bWasPolled);

	Holder.SetReferenceWithoutMarking(RefB);
	FTestPushModelFixture::CollectGarbageNow();

	const UObject* ClientRefA = Fixture.GetClientInstance(RefA);
	uint32 FrameCount = 0U;
	bWasPolled = false;
	while (!bWasPolled && FrameCount <= PollPeriod)
	{
		bWasPolled = UpdateAndSendAndCheckObjectReferenceHolderPolled(Fixture, Holder);
		++FrameCount;
		if (!bWasPolled)
		{
			UE_NET_ASSERT_TRUE(Holder.GetClientReference() == ClientRefA);
		}
	}

	UE_NET_ASSERT_TRUE(bWasPolled);
	UE_NET_ASSERT_GT(FrameCount, 1U);
	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == Fixture.GetClientInstance(RefB));
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceFrequencyLimitedRefreshedOnPollFrameAfterGCForComponent)
{
	RunObjectReferenceRefreshedOnPollFrameAfterGCTest(*this, EObjectReferenceHolderType::Component);
}

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceFrequencyLimitedRefreshedOnPollFrameAfterGCForFullyPushObject)
{
	RunObjectReferenceRefreshedOnPollFrameAfterGCTest(*this, EObjectReferenceHolderType::FullyPush);
}

// Forced prune

UE_NET_TEST_FIXTURE(FTestPushModelFixture, ObjectReferenceRefreshedByForcedPruneForFullyPushObject)
{
	SetConsoleVariable(TEXT("net.Iris.ForcePruneBeforeUpdate"), TEXT("1"));

	UTestReplicatedIrisObject* RefA = GetServer()->CreateObject();
	UTestReplicatedIrisObject* RefB = GetServer()->CreateObject();
	FObjectReferenceTestHolder Holder(*this, EObjectReferenceHolderType::FullyPush);

	ReplicateObjectReferenceToClient(*this, Holder, RefA);

	Holder.SetReferenceWithoutMarking(RefB);
	UpdateAndSend();
	UE_NET_ASSERT_TRUE(Holder.GetClientReference() == GetClientInstance(RefB));
}

}

#endif
