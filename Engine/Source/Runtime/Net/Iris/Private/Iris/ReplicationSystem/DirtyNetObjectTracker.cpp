// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DirtyNetObjectTracker.h"
#include "Iris/IrisConstants.h"
#include "Iris/Core/IrisProfiler.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationState/ReplicationStateUtil.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/LegacyPushModel.h"
#include "Iris/ReplicationSystem/ReplicationFragment.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"

#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "HAL/PlatformMisc.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Traits/IntType.h"
#include "UObject/Object.h"
#include "UObject/UObjectBaseUtility.h"

DEFINE_LOG_CATEGORY(LogIrisDirtyTracker)

namespace UE::Net::Private
{

namespace DirtyNetObjectTracker
{

static UObject* GetFirstFragmentOwner(const FReplicationFragment* Fragment)
{
	UObject* Owners[1] = {};
	FReplicationStateOwnerCollector OwnerCollector(Owners, UE_ARRAY_COUNT(Owners));
	Fragment->CollectOwner(&OwnerCollector);
	return OwnerCollector.GetOwnerCount() > 0U ? OwnerCollector.GetOwners()[0] : nullptr;
}

/** Marks the member for polling unless a lifetime condition disables it. */
static bool MarkPushBasedMemberForPolling(const FReplicationProtocol& Protocol, const FReplicationInstanceProtocol& InstanceProtocol, const FReplicationProtocol::FRepIndexToFragmentIndex& Entry)
{
	if (Entry.FragmentIndex == FReplicationProtocol::FRepIndexToFragmentIndex::InvalidEntry || Entry.MemberIndex == FReplicationProtocol::FRepIndexToFragmentIndex::InvalidEntry)
	{
		return false;
	}

	const FReplicationStateDescriptor* StateDescriptor = Protocol.ReplicationStateDescriptors[Entry.FragmentIndex];
	const FReplicationInstanceProtocol::FFragmentData& Fragment = InstanceProtocol.FragmentData[Entry.FragmentIndex];

	if (EnumHasAnyFlags(StateDescriptor->Traits, EReplicationStateTraits::HasLifetimeConditionals))
	{
		const FReplicationStateMemberChangeMaskDescriptor& ChangeMaskInfo = StateDescriptor->MemberChangeMaskDescriptors[Entry.MemberIndex];
		if (ChangeMaskInfo.BitCount > 0 && !GetMemberConditionalChangeMask(Fragment.ExternalSrcBuffer, StateDescriptor).GetBit(ChangeMaskInfo.BitOffset))
		{
			return false;
		}
	}

	FNetBitArrayView DirtyMembersForPolling = GetMemberPollMask(Fragment.ExternalSrcBuffer, StateDescriptor);
	DirtyMembersForPolling.SetBit(Entry.MemberIndex);
	return true;
}

/** Prefetches the poll mask that MarkPushBasedMemberForPolling sets. */
static void PrefetchPushBasedMemberPollMask(const FReplicationProtocol& Protocol, const FReplicationInstanceProtocol& InstanceProtocol, const FReplicationProtocol::FRepIndexToFragmentIndex& Entry)
{
	if (Entry.FragmentIndex != FReplicationProtocol::FRepIndexToFragmentIndex::InvalidEntry)
	{
		const FReplicationStateDescriptor* StateDescriptor = Protocol.ReplicationStateDescriptors[Entry.FragmentIndex];
		FPlatformMisc::Prefetch(InstanceProtocol.FragmentData[Entry.FragmentIndex].ExternalSrcBuffer, static_cast<int32>(StateDescriptor->GetMemberPollMaskOffset()));
	}
}

}

FDirtyNetObjectTracker::FDirtyNetObjectTracker()
: ReplicationSystemId(InvalidReplicationSystemId)
{
}

FDirtyNetObjectTracker::~FDirtyNetObjectTracker()
{
}

void FDirtyNetObjectTracker::Init(const FDirtyNetObjectTrackerInitParams& Params)
{
	check(Params.NetRefHandleManager != nullptr);

	NetRefHandleManager = Params.NetRefHandleManager;
	ReplicationSystemId = Params.ReplicationSystemId;
	
	NetObjectIdCount = Params.MaxInternalNetRefIndex;

	GlobalDirtyTrackerPollHandle = FGlobalDirtyNetObjectTracker::CreatePoller(FGlobalDirtyNetObjectTracker::FPreResetDelegate::CreateRaw(this, &FDirtyNetObjectTracker::ApplyGlobalDirtyObjectList));

	// Every replication system that replicates objects is a user, so that all of them use the same mode.
	FNetSlotDirtyTracker::AddUser();
	if (FNetSlotDirtyTracker::IsEnabled())
	{
		static_assert(FNetRefHandle::MaxReplicationSystemCount <= FNetSlotDirtyTracker::MaxSubscriberCount, "Every replication system must be able to register with FNetSlotDirtyTracker.");
		SlotSubscriberId = FNetSlotDirtyTracker::RegisterSubscriber(this);
		ensureMsgf(IsUsingSlotDirtyTracker(), TEXT("FDirtyNetObjectTracker::Init[%u]: Failed to register with FNetSlotDirtyTracker. Push model marks are lost."), Params.ReplicationSystemId);
	}

	SetNetObjectListsSize(Params.MaxInternalNetRefIndex);

	NetRefHandleManager->GetOnMaxInternalNetRefIndexIncreasedDelegate().AddRaw(this, &FDirtyNetObjectTracker::OnMaxInternalNetRefIndexIncreased);

	AllowExternalAccess();

	UE_LOGF(LogIrisDirtyTracker, Log, "FDirtyNetObjectTracker::Init[%u]: CurrentMaxSize: %u", ReplicationSystemId, NetObjectIdCount);
}

void FDirtyNetObjectTracker::Deinit()
{
	NetRefHandleManager->GetOnMaxInternalNetRefIndexIncreasedDelegate().RemoveAll(this);
	GlobalDirtyTrackerPollHandle.Destroy();
	bShouldResetPolledGlobalDirtyTracker = false;

	// Releases the slots only this replication system used. Owners keep their now stale push ids, which marks ignore.
	if (IsUsingSlotDirtyTracker())
	{
		FNetSlotDirtyTracker::UnregisterSubscriber(SlotSubscriberId);
		SlotSubscriberId = FNetSlotDirtyTracker::InvalidSubscriberId;
		PushSlotBindings.Empty();
		ObjectPushSlotIndices.Empty();
	}

	FNetSlotDirtyTracker::RemoveUser();
}

void FDirtyNetObjectTracker::SetNetObjectListsSize(FInternalNetRefIndex NewMaxInternalIndex)
{
	AccumulatedDirtyNetObjects.SetNumBits(NewMaxInternalIndex);
	ForceNetUpdateObjects.SetNumBits(NewMaxInternalIndex);
	DirtyNetObjects.SetNumBits(NewMaxInternalIndex);

	if (IsUsingSlotDirtyTracker())
	{
		const int32 PreviousNum = ObjectPushSlotIndices.Num();
		if (static_cast<int32>(NewMaxInternalIndex) > PreviousNum)
		{
			ObjectPushSlotIndices.SetNumUninitialized(static_cast<int32>(NewMaxInternalIndex));
			for (int32 ObjectIndex = PreviousNum; ObjectIndex < ObjectPushSlotIndices.Num(); ++ObjectIndex)
			{
				ObjectPushSlotIndices[ObjectIndex] = InvalidSlotIndex;
			}
		}
	}
}

void FDirtyNetObjectTracker::OnMaxInternalNetRefIndexIncreased(FInternalNetRefIndex NewMaxInternalIndex)
{
	SetNetObjectListsSize(NewMaxInternalIndex);
	NetObjectIdCount = NewMaxInternalIndex;
}

bool FDirtyNetObjectTracker::MarkPushbasedPropertiesDirty(FInternalNetRefIndex ObjectIndex, uint16 OwnerIndex, const FNetBitArrayView& DirtyProperties)
{
	bool bShouldMarkObjectDirty = false;

	// For now, we do not support more than a single push based owner per protocol. JIRA: UE-278338
	if (!ensure(OwnerIndex == 0U))
	{
		return false;
	}

	const FNetRefHandleManager::FReplicatedObjectData& ReplicatedObjectData = NetRefHandleManager->GetReplicatedObjectDataNoCheck(ObjectIndex);
	const FReplicationProtocol* Protocol = ReplicatedObjectData.Protocol;
	const FReplicationInstanceProtocol* InstanceProtocol = ReplicatedObjectData.InstanceProtocol;

	// Nothing to poll to or from.
	if (!InstanceProtocol || !NetRefHandleManager->GetReplicatedObjectStateBufferNoCheck(ObjectIndex))
	{
		return false;
	}
	
	if (Protocol->PushModelOwnerCount == 0U)
	{
		return false;
	}

	if (Protocol->PushModelOwnerCount > 1U)
	{
		UE_LOGF(LogIris, Error, "Failed to mark dirty due to too many pushmodel state owners ObjectIndex %d", ObjectIndex);					
		return false;
	}

	const FNetRefHandleManager* LocalNetRefHandleManager = NetRefHandleManager;
	DirtyProperties.ForAllSetBits([ObjectIndex, OwnerIndex, LocalNetRefHandleManager,  &Protocol, &InstanceProtocol, &bShouldMarkObjectDirty](uint32 RepIndex)
		{
			// Dynamic part
			const FReplicationProtocol::FRepIndexToFragmentIndexTable& FragmentIndexTable = Protocol->PushModelOwnerRepIndexToFragmentIndexTable[OwnerIndex];
			if (RepIndex >= FragmentIndexTable.NumEntries)
			{
				UE_LOGF(LogIris, Verbose, "Trying to mark invalid property dirty (Could be a disabled property). Invalid memberindex %ls : RepIndex [%d][%d]", *LocalNetRefHandleManager->PrintObjectFromIndex(ObjectIndex), OwnerIndex, RepIndex);
				return;
			}
			const FReplicationProtocol::FRepIndexToFragmentIndex FragmentIndex = FragmentIndexTable.RepIndexToFragmentIndex[RepIndex];

			if (FragmentIndex.FragmentIndex == FReplicationProtocol::FRepIndexToFragmentIndex::InvalidEntry)
			{
				return;
			}

			const FReplicationInstanceProtocol::FFragmentData& Fragment = InstanceProtocol->FragmentData[FragmentIndex.FragmentIndex];
			const FReplicationStateDescriptor* StateDescriptor = Protocol->ReplicationStateDescriptors[FragmentIndex.FragmentIndex];

			// Does this state contain this property?
			const FReplicationStateMemberRepIndexToMemberIndexDescriptor& RepIndexToMemberIndexDescriptor = StateDescriptor->MemberRepIndexToMemberIndexDescriptors[RepIndex];
			if (RepIndexToMemberIndexDescriptor.MemberIndex == FReplicationStateMemberRepIndexToMemberIndexDescriptor::InvalidEntry)
			{
				UE_LOGF(LogIris, Verbose, "Trying to mark not existing property dirty. Invalid memberindex %ls : RepIndex [%d][%d]", *LocalNetRefHandleManager->PrintObjectFromIndex(ObjectIndex), OwnerIndex, RepIndex);
				return;
			}

			// Skip custom conditionals
			{
				const EReplicationStateTraits Traits = StateDescriptor->Traits;
				if (EnumHasAnyFlags(Traits, EReplicationStateTraits::HasLifetimeConditionals))
				{
					const FReplicationStateMemberChangeMaskDescriptor& ChangeMaskInfo = StateDescriptor->MemberChangeMaskDescriptors[RepIndexToMemberIndexDescriptor.MemberIndex];

					if (ChangeMaskInfo.BitCount > 0)
					{
						FNetBitArrayView MemberConditionalChangeMask = Private::GetMemberConditionalChangeMask(Fragment.ExternalSrcBuffer, StateDescriptor);
						if (!MemberConditionalChangeMask.GetBit(ChangeMaskInfo.BitOffset))
						{
							return;
						}
					}
				}
			}

			// Mark dirty
			FNetBitArrayView DirtyMembersForPolling = GetMemberPollMask(Fragment.ExternalSrcBuffer, StateDescriptor);
			DirtyMembersForPolling.SetBit(RepIndexToMemberIndexDescriptor.MemberIndex);
			bShouldMarkObjectDirty |= true;
		}
	);

	return bShouldMarkObjectDirty;
}

const FDirtyNetObjectTracker::FPushSlotBinding* FDirtyNetObjectTracker::FindLiveBinding(FNetSlotId SlotId) const
{
	const int32 SlotIndex = static_cast<int32>(SlotId.GetIndex());
	if (!PushSlotBindings.IsValidIndex(SlotIndex))
	{
		return nullptr;
	}

	const FPushSlotBinding& Binding = PushSlotBindings[SlotIndex];
	return Binding.ObjectIndex != InvalidInternalNetRefIndex && Binding.Generation == SlotId.GetGeneration() ? &Binding : nullptr;
}

void FDirtyNetObjectTracker::ApplyDirtySlots(const FNetSlotDirtyBatch& Batch)
{
	IRIS_PROFILER_SCOPE(FDirtyNetObjectTracker_ApplyDirtySlots);

	// All state is polled while push model is disabled at runtime, as the legacy path ignores marks then.
	if (!IsIrisPushModelEnabled())
	{
		return;
	}

	using FRepIndexToFragmentIndex = FReplicationProtocol::FRepIndexToFragmentIndex;

	struct FDirtyObject
	{
		const FNetSlotDirtyBatch::FEntry* Entry = nullptr;
		const FReplicationProtocol* Protocol = nullptr;
		const FReplicationInstanceProtocol* InstanceProtocol = nullptr;
		TConstArrayView<FRepIndexToFragmentIndex> RepIndexEntries;
		FInternalNetRefIndex ObjectIndex = InvalidInternalNetRefIndex;
	};

	// The objects are spread over memory, so they are resolved a group at a time with prefetches between the steps to overlap the cache misses.
	constexpr int32 MaxGroupSize = 16;
	const TConstArrayView<FNetSlotDirtyBatch::FEntry> Entries = Batch.GetEntries();
	for (int32 GroupStart = 0; GroupStart < Entries.Num(); GroupStart += MaxGroupSize)
	{
		FDirtyObject Group[MaxGroupSize];
		int32 BoundCount = 0;
		for (const FNetSlotDirtyBatch::FEntry& Entry : Entries.Slice(GroupStart, FMath::Min(MaxGroupSize, Entries.Num() - GroupStart)))
		{
			// A slot released after the entry was gathered has no live binding.
			if (const FPushSlotBinding* Binding = FindLiveBinding(Entry.SlotId))
			{
				FPlatformMisc::Prefetch(&NetRefHandleManager->GetReplicatedObjectDataNoCheck(Binding->ObjectIndex));
				FDirtyObject& DirtyObject = Group[BoundCount++];
				DirtyObject.Entry = &Entry;
				DirtyObject.ObjectIndex = Binding->ObjectIndex;
			}
		}

		int32 ResolvedCount = 0;
		for (int32 BoundIt = 0; BoundIt < BoundCount; ++BoundIt)
		{
			FDirtyObject DirtyObject = Group[BoundIt];
			const FNetRefHandleManager::FReplicatedObjectData& ObjectData = NetRefHandleManager->GetReplicatedObjectDataNoCheck(DirtyObject.ObjectIndex);
			DirtyObject.Protocol = ObjectData.Protocol;
			DirtyObject.InstanceProtocol = ObjectData.InstanceProtocol;
			if (DirtyObject.Protocol == nullptr || DirtyObject.InstanceProtocol == nullptr || !NetRefHandleManager->GetReplicatedObjectStateBufferNoCheck(DirtyObject.ObjectIndex))
			{
				continue;
			}

			FPlatformMisc::Prefetch(DirtyObject.InstanceProtocol);
			DirtyObject.RepIndexEntries = DirtyObject.Protocol->GetPushModelRepIndexEntries();
			Group[ResolvedCount++] = DirtyObject;
		}

		// Slot bits index the RepIndex tables of all owners.
		for (const FDirtyObject& DirtyObject : MakeArrayView(Group, ResolvedCount))
		{
			const FReplicationProtocol* Protocol = DirtyObject.Protocol;
			const FReplicationInstanceProtocol* InstanceProtocol = DirtyObject.InstanceProtocol;
			const TConstArrayView<FRepIndexToFragmentIndex> RepIndexEntries = DirtyObject.RepIndexEntries;
			Batch.ForAllSetBits(*DirtyObject.Entry, [Protocol, InstanceProtocol, RepIndexEntries](uint32 Bit)
			{
				if (Bit < static_cast<uint32>(RepIndexEntries.Num()))
				{
					DirtyNetObjectTracker::PrefetchPushBasedMemberPollMask(*Protocol, *InstanceProtocol, RepIndexEntries[Bit]);
				}
			});
		}

		for (const FDirtyObject& DirtyObject : MakeArrayView(Group, ResolvedCount))
		{
			const FReplicationProtocol* Protocol = DirtyObject.Protocol;
			const FReplicationInstanceProtocol* InstanceProtocol = DirtyObject.InstanceProtocol;
			const TConstArrayView<FRepIndexToFragmentIndex> RepIndexEntries = DirtyObject.RepIndexEntries;
			bool bShouldMarkObjectDirty = false;
			Batch.ForAllSetBits(*DirtyObject.Entry, [Protocol, InstanceProtocol, RepIndexEntries, &bShouldMarkObjectDirty](uint32 Bit)
			{
				// Bits past the last owner's table, such as mask padding, have no entry. Entries without a member belong to members that aren't push based or are disabled.
				if (Bit < static_cast<uint32>(RepIndexEntries.Num()))
				{
					bShouldMarkObjectDirty |= DirtyNetObjectTracker::MarkPushBasedMemberForPolling(*Protocol, *InstanceProtocol, RepIndexEntries[Bit]);
				}
			});

			if (bShouldMarkObjectDirty)
			{
				DirtyNetObjects.SetBit(DirtyObject.ObjectIndex);
			}
		}
	}
}

bool FDirtyNetObjectTracker::BindPushBasedOwners(FInternalNetRefIndex ObjectIndex, TArrayView<uint64> FragmentBoundIds)
{
#if WITH_PUSH_MODEL
	static_assert(FNetSlotId::MaxValueBits <= FReplicationStateHeader::BoundIdBits, "Push ids must fit in the bound id of a replication state header.");

	if (!IsUsingSlotDirtyTracker())
	{
		return true;
	}

	if (!ensureMsgf(ObjectIndex < static_cast<uint32>(ObjectPushSlotIndices.Num()), TEXT("FDirtyNetObjectTracker::BindPushBasedOwners[%u]: Object index %u is out of range. The object is not replicated."), ReplicationSystemId, ObjectIndex))
	{
		return false;
	}

	const FNetRefHandleManager::FReplicatedObjectData& ObjectData = NetRefHandleManager->GetReplicatedObjectDataNoCheck(ObjectIndex);
	const FReplicationProtocol* Protocol = ObjectData.Protocol;
	const FReplicationInstanceProtocol* InstanceProtocol = ObjectData.InstanceProtocol;
	if (!ensureMsgf(Protocol != nullptr && InstanceProtocol != nullptr, TEXT("FDirtyNetObjectTracker::BindPushBasedOwners[%u]: %s has no protocol. The object is not replicated."), ReplicationSystemId, *NetRefHandleManager->PrintObjectFromIndex(ObjectIndex)))
	{
		return false;
	}

	if (Protocol->PushModelOwnerCount == 0U)
	{
		return true;
	}

	// Objects are bound once when attached and unbound when detached.
	checkSlow(ObjectPushSlotIndices[static_cast<int32>(ObjectIndex)] == InvalidSlotIndex);

	// Owner indices follow the order in which the protocol built its RepIndex tables, which includes a table for fragments without an owner.
	TArray<UObject*, TInlineAllocator<4>> Owners;
	FNetSlotId ExistingSlotId;
	for (uint32 FragmentIt = 0U; FragmentIt < InstanceProtocol->FragmentCount; ++FragmentIt)
	{
		const FReplicationFragment* Fragment = InstanceProtocol->Fragments[FragmentIt];
		if (Protocol->ReplicationStateDescriptors[FragmentIt]->MemberCount == 0U || !EnumHasAnyFlags(Fragment->GetTraits(), EReplicationFragmentTraits::HasPushBasedDirtiness))
		{
			continue;
		}

		UObject* Owner = DirtyNetObjectTracker::GetFirstFragmentOwner(Fragment);
		if (Owners.Contains(Owner))
		{
			continue;
		}

		if (!ensureMsgf(static_cast<uint32>(Owners.Num()) < Protocol->PushModelOwnerCount, TEXT("Push based owners of %s don't match its protocol. The object is not replicated."), *NetRefHandleManager->PrintObjectFromIndex(ObjectIndex)))
		{
			return false;
		}

		const uint32 OwnerIndex = static_cast<uint32>(Owners.Add(Owner));
		if (Owner == nullptr)
		{
			continue;
		}

		// The slot of another replication system that bound the object is shared. A stale push id is overwritten.
		const uint64 PushId = Owner->GetNetPushIdDynamic();
		const FNetSlotId OwnerSlotId = PushModelDirtySlot::GetSlotId(PushId);
		if (!FNetSlotDirtyTracker::IsLiveSlot(OwnerSlotId))
		{
			continue;
		}

		const FPushSlotBinding* OtherBinding = FindLiveBinding(OwnerSlotId);
		if (!ensureMsgf(OtherBinding == nullptr, TEXT("%s owns state of more than one replicated object: %s and %s. The latter is not replicated."),
			*GetNameSafe(Owner), *NetRefHandleManager->PrintObjectFromIndex(OtherBinding->ObjectIndex), *NetRefHandleManager->PrintObjectFromIndex(ObjectIndex)))
		{
			return false;
		}

		const bool bIsSameSlot = !ExistingSlotId.IsValid() || OwnerSlotId == ExistingSlotId;
		if (!ensureMsgf(bIsSameSlot && PushModelDirtySlot::GetFirstBit(PushId) == Protocol->GetPushModelOwnerFirstEntry(OwnerIndex), TEXT("Push id of %s doesn't match the slot layout of %s. The object is not replicated."),
			*GetNameSafe(Owner), *NetRefHandleManager->PrintObjectFromIndex(ObjectIndex)))
		{
			return false;
		}

		ExistingSlotId = OwnerSlotId;
	}

	if (Owners.IsEmpty())
	{
		return true;
	}

	const FNetSlotId SlotId = FNetSlotDirtyTracker::Subscribe(SlotSubscriberId, ExistingSlotId, static_cast<uint32>(Protocol->GetPushModelRepIndexEntries().Num()));
	if (!ensureMsgf(SlotId.IsValid(), TEXT("FDirtyNetObjectTracker::BindPushBasedOwners[%u]: No dirty tracker slot for %s. The object is not replicated."), ReplicationSystemId, *NetRefHandleManager->PrintObjectFromIndex(ObjectIndex)))
	{
		return false;
	}

	const uint32 SlotIndex = SlotId.GetIndex();
	if (SlotIndex >= static_cast<uint32>(PushSlotBindings.Num()))
	{
		PushSlotBindings.SetNum(static_cast<int32>(SlotIndex) + 1);
	}

	FPushSlotBinding& Binding = PushSlotBindings[static_cast<int32>(SlotIndex)];
	Binding.ObjectIndex = ObjectIndex;
	Binding.Generation = SlotId.GetGeneration();
	ObjectPushSlotIndices[static_cast<int32>(ObjectIndex)] = SlotIndex;

	for (int32 OwnerIt = 0; OwnerIt < Owners.Num(); ++OwnerIt)
	{
		const uint64 PushId = PushModelDirtySlot::MakePushId(SlotId, Protocol->GetPushModelOwnerFirstEntry(static_cast<uint32>(OwnerIt)));
		if (Owners[OwnerIt] != nullptr && Owners[OwnerIt]->GetNetPushIdDynamic() != PushId)
		{
			FNetHandleLegacyPushModelHelper::SetNetPushSlotID(Owners[OwnerIt], PushId);
		}
	}

	for (uint32 FragmentIt = 0U; FragmentIt < InstanceProtocol->FragmentCount; ++FragmentIt)
	{
		UObject* Owner = DirtyNetObjectTracker::GetFirstFragmentOwner(InstanceProtocol->Fragments[FragmentIt]);
		const int32 OwnerIt = Owner != nullptr ? Owners.Find(Owner) : INDEX_NONE;
		if (OwnerIt != INDEX_NONE)
		{
			FragmentBoundIds[static_cast<int32>(FragmentIt)] = PushModelDirtySlot::MakePushId(SlotId, Protocol->GetPushModelOwnerFirstEntry(static_cast<uint32>(OwnerIt)));
		}
	}
#endif
	return true;
}

void FDirtyNetObjectTracker::UnbindPushBasedOwners(FInternalNetRefIndex ObjectIndex, EPushBasedOwnerUnbind Unbind)
{
#if WITH_PUSH_MODEL
	if (!IsUsingSlotDirtyTracker() || ObjectIndex >= static_cast<uint32>(ObjectPushSlotIndices.Num()))
	{
		return;
	}

	const uint32 SlotIndex = ObjectPushSlotIndices[static_cast<int32>(ObjectIndex)];
	if (SlotIndex == InvalidSlotIndex)
	{
		return;
	}

	ObjectPushSlotIndices[static_cast<int32>(ObjectIndex)] = InvalidSlotIndex;
	FPushSlotBinding& Binding = PushSlotBindings[static_cast<int32>(SlotIndex)];
	const FNetSlotId SlotId(SlotIndex, Binding.Generation);
	Binding = FPushSlotBinding();
	if (!FNetSlotDirtyTracker::Unsubscribe(SlotSubscriberId, SlotId) || Unbind != EPushBasedOwnerUnbind::ClearPushIds)
	{
		return;
	}

	if (const FReplicationInstanceProtocol* InstanceProtocol = NetRefHandleManager->GetReplicatedObjectDataNoCheck(ObjectIndex).InstanceProtocol)
	{
		for (const FReplicationFragment* Fragment : MakeArrayView(InstanceProtocol->Fragments, InstanceProtocol->FragmentCount))
		{
			UObject* Owner = DirtyNetObjectTracker::GetFirstFragmentOwner(Fragment);
			if (IsValid(Owner) && PushModelDirtySlot::GetSlotId(Owner->GetNetPushIdDynamic()) == SlotId)
			{
				FNetHandleLegacyPushModelHelper::ClearNetPushID(Owner);
			}
		}
	}
#endif
}

void FDirtyNetObjectTracker::ApplyGlobalDirtyObjectList()
{
	if (FGlobalDirtyNetObjectTracker::IsUsingPerPropertyDirtyTracking())
	{
		if (UReplicationSystem* ReplicationSystem = GetReplicationSystem(ReplicationSystemId))
		{
			FReplicationConditionals& Conditionals = ReplicationSystem->GetReplicationSystemInternal()->GetConditionals();

			const FGlobalDirtyNetObjectTracker::FDirtyHandleAndPropertyMap& GlobalDirtyNetObjects = FGlobalDirtyNetObjectTracker::GetDirtyNetObjectsAndProperties(GlobalDirtyTrackerPollHandle);
			for (const FGlobalDirtyNetObjectTracker::FDirtyHandleAndPropertyMap::ElementType& Element : GlobalDirtyNetObjects)
			{
				const FNetHandle NetHandle = Element.Key;

				const FInternalNetRefIndex NetObjectIndex = NetRefHandleManager->GetInternalIndexFromNetHandle(NetHandle);
				if (NetObjectIndex != InvalidInternalNetRefIndex)
				{
					// Update changemasks based on rep-indices marked dirty
					const FGlobalDirtyNetObjectTracker::FDirtyPropertyStorage& DirtyPropertyData = Element.Value;
					if (DirtyPropertyData.Num())
					{
						const uint32 BitCount = DirtyPropertyData.Num() * sizeof(FGlobalDirtyNetObjectTracker::FDirtyPropertyStorage::ElementType) * 8U;						
						constexpr uint32 OwnerIndex = 0U; // Always 0 as we currently onyly support a single push based fragment owner

						FNetBitArrayView DirtyRepIndices = MakeNetBitArrayView(DirtyPropertyData.GetData(), BitCount, FNetBitArrayView::NoResetNoValidate);
						if (const bool bShouldMarkObjectDirty = MarkPushbasedPropertiesDirty(NetObjectIndex, OwnerIndex, DirtyRepIndices))
						{
							// MarkObjectDirty
							DirtyNetObjects.SetBit(NetObjectIndex);							
						}
					}
					else
					{
						// If it was an explicit dirty call for the object, mark object dirty
						DirtyNetObjects.SetBit(NetObjectIndex);
					}
				}
			}
		}
	}
	else
	{
		const TSet<FNetHandle>& GlobalDirtyNetObjects = FGlobalDirtyNetObjectTracker::GetDirtyNetObjects(GlobalDirtyTrackerPollHandle);
		for (FNetHandle NetHandle : GlobalDirtyNetObjects)
		{
			const FInternalNetRefIndex NetObjectIndex = NetRefHandleManager->GetInternalIndexFromNetHandle(NetHandle);
			if (NetObjectIndex != InvalidInternalNetRefIndex)
			{
				DirtyNetObjects.SetBit(NetObjectIndex);
			}
		}
	}
}

void FDirtyNetObjectTracker::ApplyAndTryResetGlobalDirtyObjectList()
{
	ApplyGlobalDirtyObjectList();

	FGlobalDirtyNetObjectTracker::ResetDirtyNetObjectsIfSinglePoller(GlobalDirtyTrackerPollHandle);

	bShouldResetPolledGlobalDirtyTracker = true;
}

void FDirtyNetObjectTracker::UpdateDirtyNetObjects()
{
	if (!GlobalDirtyTrackerPollHandle.IsValid())
	{
		return;
	}

	IRIS_PROFILER_SCOPE(FDirtyNetObjectTracker_UpdateDirtyNetObjects)

	LockExternalAccess();

	ApplyAndTryResetGlobalDirtyObjectList();

	if (IsUsingSlotDirtyTracker())
	{
		FNetSlotDirtyTracker::Collect(SlotSubscriberId);
	}

	const uint32 NumWords = AccumulatedDirtyNetObjects.GetNumWords();

	// Note: We use the actual GlobalScopableInternalIndices BitArray as we allow new (sub)objects to be added
	// during the NetUpdate and we do not want them to be removed from the set of dirty objects.
	const FNetBitArrayView GlobalScopeList = NetRefHandleManager->GetGlobalScopableInternalIndices();
	const uint32* GlobalScopeListData = GlobalScopeList.GetDataChecked(NumWords);
	
	uint32* AccumulatedDirtyNetObjectsData = AccumulatedDirtyNetObjects.GetDataChecked(NumWords);
	uint32* DirtyNetObjectsData = DirtyNetObjects.GetDataChecked(NumWords);
		
	for (uint32 WordIndex = 0; WordIndex < NumWords; ++WordIndex)
	{
		// Due to objects having been marked as dirty and later removed we must make sure that all dirty objects are still in scope.
		uint32 DirtyObjectWord = DirtyNetObjectsData[WordIndex] & GlobalScopeListData[WordIndex];
		DirtyNetObjectsData[WordIndex] = DirtyObjectWord;

		// Add the latest dirty objects to the accumulated list and remove no-longer scoped objects that have never been copied.
		AccumulatedDirtyNetObjectsData[WordIndex] = (AccumulatedDirtyNetObjectsData[WordIndex] | DirtyNetObjectsData[WordIndex]) & GlobalScopeListData[WordIndex];
	}

	AllowExternalAccess();
}

void FDirtyNetObjectTracker::UpdateAndLockDirtyNetObjects()
{
	if (!GlobalDirtyTrackerPollHandle.IsValid())
	{
		return;
	}
	
	UpdateDirtyNetObjects();

	FGlobalDirtyNetObjectTracker::LockDirtyListUntilReset(GlobalDirtyTrackerPollHandle);
}

void FDirtyNetObjectTracker::UpdateAccumulatedDirtyList()
{
	IRIS_PROFILER_SCOPE(FDirtyNetObjectTracker_UpdateDirtyNetObjects)
	AccumulatedDirtyNetObjects.Combine(DirtyNetObjects, FNetBitArray::OrOp);
}

void FDirtyNetObjectTracker::MarkNetObjectDirty(FInternalNetRefIndex NetObjectIndex)
{
#if UE_NET_THREAD_SAFETY_CHECK
	checkf(bIsExternalAccessAllowed, TEXT("Cannot mark objects dirty while the bitarray is locked for modifications."));
#endif

	if (NetObjectIndex >= NetObjectIdCount || NetObjectIndex == InvalidInternalNetRefIndex)
	{
		UE_LOGF(LogIrisDirtyTracker, Warning, "FDirtyNetObjectTracker::MarkNetObjectDirty received invalid NetObjectIndex: %u | Max: %u", NetObjectIndex, NetObjectIdCount);
		return;
	}

#if UE_NET_IRIS_CSV_STATS
	PushModelDirtyObjectsCount += (DirtyNetObjects.IsBitSet(NetObjectIndex) ? 0 : 1);
#endif

	const uint32 BitOffset = NetObjectIndex;
	const StorageType BitMask = StorageType(1) << (BitOffset & (StorageTypeBitCount - 1));

	uint32* DirtyNetObjectsData = DirtyNetObjects.GetData();

	DirtyNetObjectsData[BitOffset/StorageTypeBitCount] |= BitMask;

	UE_LOGF(LogIrisDirtyTracker, Verbose, "FDirtyNetObjectTracker::MarkNetObjectDirty[%u]: %ls", ReplicationSystemId, *NetRefHandleManager->PrintObjectFromIndex(NetObjectIndex));
}

void FDirtyNetObjectTracker::ForceNetUpdate(FInternalNetRefIndex NetObjectIndex)
{
#if UE_NET_IRIS_CSV_STATS
	ForceNetUpdateObjectsCount += (ForceNetUpdateObjects.IsBitSet(NetObjectIndex)?0:1);
#endif

	ForceNetUpdateObjects.SetBit(NetObjectIndex);

	// Flag the object dirty so we update filters etc too
	MarkNetObjectDirty(NetObjectIndex);

	UE_LOGF(LogIrisDirtyTracker, Verbose, "FDirtyNetObjectTracker::ForceNetUpdateObjects[%u]: %ls", ReplicationSystemId, *NetRefHandleManager->PrintObjectFromIndex(NetObjectIndex));
}

void FDirtyNetObjectTracker::LockExternalAccess()
{
#if UE_NET_THREAD_SAFETY_CHECK
	bIsExternalAccessAllowed = false;
#endif
}

void FDirtyNetObjectTracker::AllowExternalAccess()
{
#if UE_NET_THREAD_SAFETY_CHECK
	bIsExternalAccessAllowed = true;
#endif
}

FNetBitArrayView FDirtyNetObjectTracker::GetDirtyNetObjectsThisFrame()
{
#if UE_NET_THREAD_SAFETY_CHECK
	checkf(!bIsExternalAccessAllowed, TEXT("Cannot access the DirtyNetObjects bitarray unless its locked for multithread access."));
#endif
	return MakeNetBitArrayView(DirtyNetObjects);
}

void FDirtyNetObjectTracker::ReconcilePolledList(const FNetBitArrayView& ObjectsPolled)
{
	LockExternalAccess();

	if (bShouldResetPolledGlobalDirtyTracker)
	{
		bShouldResetPolledGlobalDirtyTracker = false;
		FGlobalDirtyNetObjectTracker::ResetDirtyNetObjects(GlobalDirtyTrackerPollHandle);
	}

	// Clear ForceNetUpdate from every object that were polled.
	MakeNetBitArrayView(ForceNetUpdateObjects).Combine(ObjectsPolled, FNetBitArrayView::AndNotOp);

	// Clear dirty flags for objects that were polled
	MakeNetBitArrayView(AccumulatedDirtyNetObjects).Combine(ObjectsPolled, FNetBitArrayView::AndNotOp);

	// Clear the current frame dirty objects
	DirtyNetObjects.ClearAllBits();

	// From here other replication systems may apply slot entries to this one.
	if (IsUsingSlotDirtyTracker())
	{
		FNetSlotDirtyTracker::EndCollect(SlotSubscriberId);
	}

	AllowExternalAccess();
}

#if UE_NET_IRIS_CSV_STATS
void FDirtyNetObjectTracker::ReportCSVStats()
{
	CSV_CUSTOM_STAT(Iris, PushModelDirtyObjects, PushModelDirtyObjectsCount, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(Iris, ForceNetUpdateObjects, ForceNetUpdateObjectsCount, ECsvCustomStatOp::Set);

	PushModelDirtyObjectsCount = 0;
	ForceNetUpdateObjectsCount = 0;
}
#endif

#pragma region GlobalFunctions

void MarkNetObjectStateDirty(uint32 ReplicationSystemId, FInternalNetRefIndex NetObjectIndex)
{
	if (UReplicationSystem* ReplicationSystem = GetReplicationSystem(ReplicationSystemId))
	{
		FDirtyNetObjectTracker& DirtyNetObjectTracker = ReplicationSystem->GetReplicationSystemInternal()->GetDirtyNetObjectTracker();
		DirtyNetObjectTracker.MarkNetObjectDirty(NetObjectIndex);
	}
}

void ForceNetUpdate(uint32 ReplicationSystemId, FInternalNetRefIndex NetObjectIndex)
{
	if (UReplicationSystem* ReplicationSystem = GetReplicationSystem(ReplicationSystemId))
	{
		FDirtyNetObjectTracker& DirtyNetObjectTracker = ReplicationSystem->GetReplicationSystemInternal()->GetDirtyNetObjectTracker();
		DirtyNetObjectTracker.ForceNetUpdate(NetObjectIndex);
	}
}

#pragma endregion

} // end namespace UE::Net::Private
