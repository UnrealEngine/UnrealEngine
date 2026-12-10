// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Serialization/GameplayTagCountContainerReplicationFragment.h"

#include "AbilitySystemComponent.h"
#include "Engine/NetConnection.h"
#include "GameFramework/Actor.h"
#include "GameplayEffectTypes.h"
#include "Iris/ReplicationState/ReplicationStateDescriptor.h"
#include "Iris/ReplicationSystem/ReplicationOperations.h"
#include "Iris/Serialization/NetSerializationContext.h"
#include "Iris/Serialization/NetSerializer.h"

extern TAutoConsoleVariable<bool> CVarGESimOnlyTags;

namespace UE::Net
{

namespace GameplayTagCountContainerReplication
{

/** True when the state being applied arrived over the connection that owns the ability system's actor. */
static bool IsApplyingToOwningConnection(const UAbilitySystemComponent* AbilitySystem, FReplicationStateApplyContext& Context)
{
	if (AbilitySystem == nullptr || Context.NetSerializationContext == nullptr)
	{
		return false;
	}

	const AActor* OwningActor = AbilitySystem->GetOwner();
	if (OwningActor == nullptr)
	{
		return false;
	}

	// Deliberately only conclusive when the owner resolves to a connection: a simulated proxy has no owning
	// connection locally, which is exactly the non-owner case.
	const UNetConnection* OwningConnection = OwningActor->GetNetConnection();
	if (OwningConnection == nullptr)
	{
		return false;
	}

	const uint32 ConnectionId = Context.NetSerializationContext->GetLocalConnectionId();
	UObject* ConnectionUserData = Context.NetSerializationContext->GetLocalConnectionUserData(ConnectionId);

	return OwningConnection == Cast<UNetConnection>(ConnectionUserData);
}

/**
 * Legacy withheld SimulatedTagOnly tags from the owner entirely, so the owner's own state stays authoritative for
 * them. The payload now carries them to every connection, so the owner drops them here instead. Gated on the same
 * cvar legacy gated its send on.
 */
static bool IsWithheldFromConnection(const FGameplayTagCountItem& Item, bool bIsOwningConnection)
{
	return bIsOwningConnection
		&& Item.ReplicationState == EGameplayTagReplicationState::SimulatedTagOnly
		&& CVarGESimOnlyTags.GetValueOnAnyThread();
}

/**
 * Mirrors the count gate legacy applied at send time:
 * bPackCount = ReplicationState >= (bNetOwner ? CountToOwner : TagAndCountToAll), count 1 otherwise.
 */
static int32 GetCountForConnection(const FGameplayTagCountItem& Item, bool bIsOwningConnection)
{
	const EGameplayTagReplicationState CountThreshold = bIsOwningConnection
		? EGameplayTagReplicationState::CountToOwner
		: EGameplayTagReplicationState::TagAndCountToAll;

	return Item.ReplicationState >= CountThreshold ? Item.Count : 1;
}

}


FReplicationFragment* CreateAndRegisterGameplayTagCountContainerReplicationFragment(UObject* Owner, const FReplicationStateDescriptor* Descriptor, FFragmentRegistrationContext& Context)
{
	if (FGameplayTagCountContainerReplicationFragment* Fragment = new FGameplayTagCountContainerReplicationFragment(Context.GetFragmentTraits() | EReplicationFragmentTraits::DeleteWithInstanceProtocol, Owner, Descriptor))
	{
		Fragment->Register(Context);
		return Fragment;
	}

	return nullptr;
}

FGameplayTagCountContainerReplicationFragment::FGameplayTagCountContainerReplicationFragment(EReplicationFragmentTraits InTraits, UObject* InOwner, const FReplicationStateDescriptor* InDescriptor)
: FReplicationFragment(InTraits)
, ReplicationStateDescriptor(InDescriptor)
, Owner(InOwner)
{
	// Applying into the live container is the entire point of this fragment, so no temporary target state.
	Traits |= EReplicationFragmentTraits::HasPersistentTargetStateBuffer;

	if (EnumHasAnyFlags(InTraits, EReplicationFragmentTraits::CanReplicate))
	{
		Traits |= EReplicationFragmentTraits::NeedsPoll;

		// Only a subset of the container replicates and the serializer is the only thing that knows which, so
		// dirtiness has to come from its IsEqual rather than a member-wise compare.
		check(EnumHasAnyFlags(InDescriptor->Traits, EReplicationStateTraits::UseSerializerIsEqual));

		SrcReplicationState = MakeUnique<FPropertyReplicationState>(InDescriptor);
	}

#if WITH_PUSH_MODEL
	if (EnumHasAnyFlags(InDescriptor->Traits, EReplicationStateTraits::HasPushBasedDirtiness))
	{
		Traits |= EReplicationFragmentTraits::HasPushBasedDirtiness;
		if (EnumHasAnyFlags(InDescriptor->Traits, EReplicationStateTraits::HasFullPushBasedDirtiness))
		{
			Traits |= EReplicationFragmentTraits::HasFullPushBasedDirtiness;
		}
	}
#endif

	if (EnumHasAnyFlags(InTraits, EReplicationFragmentTraits::CanReceive))
	{
		if (EnumHasAnyFlags(InDescriptor->Traits, EReplicationStateTraits::HasRepNotifies))
		{
			ensureMsgf(!EnumHasAnyFlags(InDescriptor->Traits, EReplicationStateTraits::KeepPreviousState), TEXT("FGameplayTagCountContainerReplicationFragment doesn't support OnRep calls with previous value."));
		}

		Traits |= EReplicationFragmentTraits::HasRepNotifies | EReplicationFragmentTraits::NeedsLegacyCallbacks;
	}
}

void FGameplayTagCountContainerReplicationFragment::Register(FFragmentRegistrationContext& Context)
{
	FPropertyReplicationState* ReplicationState = SrcReplicationState.Get();
	Context.RegisterReplicationFragment(this, ReplicationStateDescriptor.GetReference(), (ReplicationState ? ReplicationState->GetStateBuffer() : nullptr));
}

void FGameplayTagCountContainerReplicationFragment::ApplyReplicatedState(FReplicationStateApplyContext& ApplyContext) const
{
	using namespace GameplayTagCountContainerReplication;

	uint8* ExternalStatePointer = reinterpret_cast<uint8*>(Owner) + ReplicationStateDescriptor->MemberProperties[0]->GetOffset_ForGC();
	FGameplayTagCountContainer* LiveContainer = reinterpret_cast<FGameplayTagCountContainer*>(ExternalStatePointer);

	// Dequantize into a scratch container first. The payload carries every replicating tag with its real count, so
	// this connection's view has to be derived before anything touches the live container. The external state has no
	// ReplicationStateHeader in front of it, so the serializer is called directly.
	FGameplayTagCountContainer ReceivedContainer;
	FNetDequantizeArgs DequantizeArgs = {};
	DequantizeArgs.Source = NetSerializerValuePointer(ApplyContext.StateBufferData.RawStateBuffer);
	DequantizeArgs.Target = NetSerializerValuePointer(&ReceivedContainer);
	DequantizeArgs.NetSerializerConfig = ReplicationStateDescriptor->MemberSerializerDescriptors[0].SerializerConfig;

	const FNetSerializer* Serializer = ReplicationStateDescriptor->MemberSerializerDescriptors[0].Serializer;
	Serializer->Dequantize(*ApplyContext.NetSerializationContext, DequantizeArgs);

	const bool bIsOwningConnection = IsApplyingToOwningConnection(Cast<UAbilitySystemComponent>(Owner), ApplyContext);

	// Applying through the live container's own SetTagCount is what preserves the delegate map and lets the
	// container broadcast its tag-change events, rather than having a copy overwrite both.
	TArray<FGameplayTag> AppliedTags;
	AppliedTags.Reserve(ReceivedContainer.Items.Num());

	for (const FGameplayTagCountItem& ReceivedItem : ReceivedContainer.Items)
	{
		if (IsWithheldFromConnection(ReceivedItem, bIsOwningConnection))
		{
			continue;
		}

		LiveContainer->SetTagCount(ReceivedItem.Tag, GetCountForConnection(ReceivedItem, bIsOwningConnection), ReceivedItem.ReplicationState);
		AppliedTags.Add(ReceivedItem.Tag);
	}

	// A tag this fragment applied before and the payload no longer carries has been removed on the server. Absence
	// alone is not enough to conclude that: locally added and predicted tags are absent from every payload, and
	// clearing those would undo work the client legitimately did. Legacy avoided the question by sending an explicit
	// removals list; the previous payload is the equivalent signal here.
	for (const FGameplayTag& PreviouslyAppliedTag : PreviouslyAppliedTags)
	{
		if (AppliedTags.Contains(PreviouslyAppliedTag))
		{
			continue;
		}

		const FGameplayTagCountItem* LiveItem = LiveContainer->Items.FindByPredicate(
			[&PreviouslyAppliedTag](const FGameplayTagCountItem& Item)
			{
				return Item.Tag == PreviouslyAppliedTag;
			});

		if (LiveItem != nullptr)
		{
			// Read the state before clearing: SetTagCount mutates Items and invalidates LiveItem.
			const EGameplayTagReplicationState RemovedState = LiveItem->ReplicationState;
			LiveContainer->SetTagCount(PreviouslyAppliedTag, 0, RemovedState);
		}
	}

	PreviouslyAppliedTags = MoveTemp(AppliedTags);
}

bool FGameplayTagCountContainerReplicationFragment::PollReplicatedState(FReplicationStatePollContext& Context)
{
	const bool bPoll = EnumHasAnyFlags(Context.PollFlags, EReplicationFragmentPollFlags::PollAllState) ||
		(EnumHasAnyFlags(Context.PollFlags, EReplicationFragmentPollFlags::PollDirtyState) && (!EnumHasAnyFlags(EReplicationFragmentTraits::HasPushBasedDirtiness, Traits) || SrcReplicationState->IsDirtyForPolling()));

	if (bPoll)
	{
		return SrcReplicationState->PollPropertyReplicationState(Owner);
	}

	return SrcReplicationState->IsDirty(0);
}

void FGameplayTagCountContainerReplicationFragment::CollectOwner(FReplicationStateOwnerCollector* Owners) const
{
	Owners->AddOwner(Owner);
}

void FGameplayTagCountContainerReplicationFragment::CallRepNotifies(FReplicationStateApplyContext& Context)
{
	CallRepNotify(Context);
}

void FGameplayTagCountContainerReplicationFragment::CallRepNotify(FReplicationStateApplyContext& ApplyContext)
{
	if (const UFunction* RepNotifyFunction = ReplicationStateDescriptor->MemberPropertyDescriptors[0].RepNotifyFunction)
	{
		if (ApplyContext.bIsInit)
		{
			const uint8* ReceivedState = ApplyContext.StateBufferData.RawStateBuffer;
			const uint8* DefaultState = ReplicationStateDescriptor->DefaultStateBuffer;

			if (FReplicationStateOperations::IsEqualQuantizedState(*ApplyContext.NetSerializationContext, ReceivedState, DefaultState, ReplicationStateDescriptor))
			{
				return;
			}
		}

		Owner->ProcessEvent(const_cast<UFunction*>(RepNotifyFunction), nullptr);
	}
}

}
