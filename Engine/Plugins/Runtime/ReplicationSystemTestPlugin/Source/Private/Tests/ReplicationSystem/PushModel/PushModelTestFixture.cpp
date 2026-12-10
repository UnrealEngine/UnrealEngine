// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/ReplicationSystem/PushModel/PushModelTestFixture.h"
#include "HAL/IConsoleManager.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/PropertyReplicationFragment.h"
#include "Iris/ReplicationSystem/ReplicationFragment.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationState/ReplicationStateDescriptor.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/Core/Trace/NetDebugName.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Net::Private
{

void FTestPushModelFixture::SetUp()
{
	ConfigureBeforeServerCreation();
	FReplicationSystemServerClientTestFixture::SetUp();
	Client = CreateClient();
}

void FTestPushModelFixture::TearDown()
{
	FReplicationSystemServerClientTestFixture::TearDown();
	Client = nullptr;

	for (int32 Index = ConsoleVariablesToRestore.Num() - 1; Index >= 0; --Index)
	{
		const FConsoleVariableRestoreInfo& RestoreInfo = ConsoleVariablesToRestore[Index];
		RestoreInfo.ConsoleVariable->Set(*RestoreInfo.PreviousValue, ECVF_SetByCode);
	}
	ConsoleVariablesToRestore.Reset();
}

bool FTestPushModelFixture::UpdateAndSend(bool bDeliver)
{
	return Server->UpdateAndSend(Clients, bDeliver);
}

bool FTestPushModelFixture::UpdateAndSendUntilIdle(uint32 MaxIterations)
{
	for (uint32 Iteration = 0; Iteration < MaxIterations; ++Iteration)
	{
		if (!Server->UpdateAndSend(Clients))
		{
			return true;
		}
	}

	return false;
}

void FTestPushModelFixture::UpdateAndSendWithProbe(TFunctionRef<void()> Probe)
{
	Server->NetUpdate();

	Probe();

	TArray<FReplicationSystemTestClient*> ClientsWithData;
	for (FReplicationSystemTestClient* TestClient : Clients)
	{
		if (Server->SendTo(TestClient))
		{
			ClientsWithData.Add(TestClient);
		}
	}

	Server->PostSendUpdate();

	for (FReplicationSystemTestClient* TestClient : ClientsWithData)
	{
		Server->DeliverTo(TestClient, DeliverPacket);
	}
}

UObject* FTestPushModelFixture::GetClientInstance(const UObject* ServerObject, FReplicationSystemTestClient* InClient) const
{
	if (ServerObject == nullptr)
	{
		return nullptr;
	}

	const FReplicationSystemTestClient* TargetClient = InClient ? InClient : Client;
	return TargetClient->ReplicationBridge->GetReplicatedObject(GetHandle(ServerObject));
}

FNetRefHandleManager& FTestPushModelFixture::GetNetRefHandleManager() const
{
	return Server->GetReplicationSystem()->GetReplicationSystemInternal()->GetNetRefHandleManager();
}

FNetRefHandle FTestPushModelFixture::GetHandle(const UObject* ServerObject) const
{
	return Server->ReplicationBridge->GetReplicatedRefHandle(ServerObject);
}

FInternalNetRefIndex FTestPushModelFixture::GetInternalIndex(const UObject* ServerObject) const
{
	return GetNetRefHandleManager().GetInternalIndex(GetHandle(ServerObject));
}

EReplicationInstanceProtocolTraits FTestPushModelFixture::GetInstanceTraits(const UObject* ServerObject) const
{
	const FReplicationInstanceProtocol* InstanceProtocol = Server->ReplicationBridge->GetReplicationInstanceProtocol(GetHandle(ServerObject));
	return InstanceProtocol ? InstanceProtocol->InstanceTraits : EReplicationInstanceProtocolTraits::None;
}

bool FTestPushModelFixture::IsPolledOnlyWhenDirty(const UObject* ServerObject) const
{
	return GetNetRefHandleManager().GetObjectsPolledOnlyWhenDirty().GetBit(GetInternalIndex(ServerObject));
}

bool FTestPushModelFixture::IsDirtyObjectToQuantize(const UObject* ServerObject) const
{
	return GetNetRefHandleManager().GetDirtyObjectsToQuantize().GetBit(GetInternalIndex(ServerObject));
}

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
int32 FTestPushModelFixture::GetPushModelValidationReportedMemberCount() const
{
	return Server->GetReplicationSystem()->GetReplicationSystemInternal()->GetPushModelValidationReportedMembers().Num();
}
#endif

bool FTestPushModelFixture::FindPolledMember(const UObject* ServerObject, const UObject* FragmentOwner, const TCHAR* MemberName, const FPropertyReplicationState*& OutState, uint32& OutMemberIndex) const
{
	const FNetRefHandle Handle = GetHandle(ServerObject);
	const FReplicationInstanceProtocol* InstanceProtocol = Server->ReplicationBridge->GetReplicationInstanceProtocol(Handle);
	const FReplicationProtocol* Protocol = Server->GetReplicationSystem()->GetReplicationProtocol(Handle);
	if (InstanceProtocol == nullptr || Protocol == nullptr)
	{
		return false;
	}

	UObject* FragmentOwners[1] = {};
	FReplicationStateOwnerCollector FragmentOwnerCollector(FragmentOwners, UE_ARRAY_COUNT(FragmentOwners));
	for (uint32 StateIndex = 0; StateIndex < Protocol->ReplicationStateCount; ++StateIndex)
	{
		// Custom fragments, such as fast arrays, can have a property replication state without being a FPropertyReplicationFragment.
		const FReplicationStateDescriptor* Descriptor = Protocol->ReplicationStateDescriptors[StateIndex];
		if (Descriptor->CreateAndRegisterReplicationFragmentFunction != nullptr || !EnumHasAnyFlags(InstanceProtocol->FragmentData[StateIndex].Traits, EReplicationFragmentTraits::HasPropertyReplicationState))
		{
			continue;
		}

		const FReplicationFragment* Fragment = InstanceProtocol->Fragments[StateIndex];
		FragmentOwnerCollector.Reset();
		Fragment->CollectOwner(&FragmentOwnerCollector);
		if (FragmentOwnerCollector.GetOwnerCount() == 0 || FragmentOwnerCollector.GetOwners()[0] != FragmentOwner)
		{
			continue;
		}

		for (uint32 MemberIndex = 0; MemberIndex < Descriptor->MemberCount; ++MemberIndex)
		{
			if (FCString::Strcmp(Descriptor->MemberDebugDescriptors[MemberIndex].DebugName->Name, MemberName) == 0)
			{
				OutState = static_cast<const FPropertyReplicationFragment*>(Fragment)->GetPropertyReplicationState();
				OutMemberIndex = MemberIndex;
				return true;
			}
		}
	}

	return false;
}

FObjectPoller::FPreUpdateAndPollStats FTestPushModelFixture::PollObjects(const FNetBitArrayView& ObjectsConsideredForPolling)
{
	FObjectPoller::FInitParams PollerInitParams;
	PollerInitParams.ObjectReplicationBridge = Server->GetReplicationBridge();
	PollerInitParams.ReplicationSystemInternal = Server->GetReplicationSystem()->GetReplicationSystemInternal();

	FObjectPoller Poller(PollerInitParams);
	Poller.PollAndCopyObjects(ObjectsConsideredForPolling);

	return Poller.GetPollStats();
}

void FTestPushModelFixture::ForcePollObject(const UObject* ServerObject)
{
	Server->GetReplicationBridge()->PreSendUpdateSingleHandle(GetHandle(ServerObject));
}

void FTestPushModelFixture::SetConsoleVariable(const TCHAR* Name, const TCHAR* Value)
{
	IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(Name);
	check(ConsoleVariable != nullptr);

	ConsoleVariablesToRestore.Add({ConsoleVariable, ConsoleVariable->GetString()});
	ConsoleVariable->Set(Value, ECVF_SetByCode);
}

void FTestPushModelFixture::CollectGarbageNow()
{
	constexpr bool bPerformFullPurge = false;
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, bPerformFullPurge);
}

void FTestPushModelFixture::MarkComponentRawObjectRefDirty(UTestReplicatedIrisPushModelComponentWithObjectReference* Component)
{
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestReplicatedIrisPushModelComponentWithObjectReference, RawObjectPtrRef, Component);
}

void FTestPushModelFixture::MarkComponentWeakObjectRefDirty(UTestReplicatedIrisPushModelComponentWithObjectReference* Component)
{
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestReplicatedIrisPushModelComponentWithObjectReference, WeakObjectPtrObjectRef, Component);
}

void FTestPushModelParallelFixture::ConfigureBeforeServerCreation()
{
	ServerParamsOverride.bAllowParallelTasks = true;
}

void FTestPushModelNoPerPropertyDirtyTrackingFixture::ConfigureBeforeServerCreation()
{
	SetConsoleVariable(TEXT("net.Iris.UsePerPropertyDirtyTracking"), TEXT("0"));
}

void FTestPushModelNoPreFilterFixture::ConfigureBeforeServerCreation()
{
	SetConsoleVariable(TEXT("net.Iris.Poll.FilterOutNonDirtyPushBasedObjects"), TEXT("0"));
}

void FTestPushModelParallelNoPreFilterFixture::ConfigureBeforeServerCreation()
{
	FTestPushModelParallelFixture::ConfigureBeforeServerCreation();
	SetConsoleVariable(TEXT("net.Iris.Poll.FilterOutNonDirtyPushBasedObjects"), TEXT("0"));
}

void FTestPushModelFullSubObjectPropagationFixture::ConfigureBeforeServerCreation()
{
	SetConsoleVariable(TEXT("net.Iris.Poll.SkipPushBasedSubObjectPropagation"), TEXT("0"));
}

void FTestPushModelSlotDirtyTrackerFixture::ConfigureBeforeServerCreation()
{
	SetConsoleVariable(TEXT("net.Iris.UseSlotDirtyTracker"), TEXT("1"));
	SetConsoleVariable(TEXT("net.Iris.SlotDirtyTracker.UseMultiOwnerPushModel"), TEXT("1"));
}

void FTestPushModelSlotDirtyTrackerParallelFixture::ConfigureBeforeServerCreation()
{
	FTestPushModelSlotDirtyTrackerFixture::ConfigureBeforeServerCreation();
	ServerParamsOverride.bAllowParallelTasks = true;
}

void FTestPushModelGlobalDirtyTrackerFixture::ConfigureBeforeServerCreation()
{
	SetConsoleVariable(TEXT("net.Iris.UseSlotDirtyTracker"), TEXT("0"));
}

void FTestPushModelNoMultiOwnerPushModelFixture::ConfigureBeforeServerCreation()
{
	SetConsoleVariable(TEXT("net.Iris.UseSlotDirtyTracker"), TEXT("1"));
	SetConsoleVariable(TEXT("net.Iris.SlotDirtyTracker.UseMultiOwnerPushModel"), TEXT("0"));
}

FGarbageEliminationScope::FGarbageEliminationScope()
: bWasGarbageEliminationEnabled(UObjectBaseUtility::IsGarbageEliminationEnabled())
{
	UObjectBaseUtility::ForceSetGarbageEliminationEnabledForTest(true);
}

FGarbageEliminationScope::~FGarbageEliminationScope()
{
	UObjectBaseUtility::ForceSetGarbageEliminationEnabledForTest(bWasGarbageEliminationEnabled);
}

}
