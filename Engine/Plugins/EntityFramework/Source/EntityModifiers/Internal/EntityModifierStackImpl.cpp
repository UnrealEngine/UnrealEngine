// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityModifierStackImpl.h"

#include "Entity.h"
#include "EntityModifierBase.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphNetAPI.h"

void UEntityModifierStackImpl::AddReplicatedData(const FVerseModifierStackEntry& InEntry) const
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	if(ensure(Entity && Entity->IsInitialized()))
	{
		if (verse::replication_component* ReplicationComponent = Entity->GetComponentByType<verse::replication_component>())
		{
			ReplicationComponent->AddReplicatedData(InEntry.GetCancelable().GetObject(), COND_None);
		}
	}
}

void UEntityModifierStackImpl::RemoveReplicatedData(const FVerseModifierStackEntry& InEntry) const
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	if(Entity && Entity->IsInitialized())
	{
		if (verse::replication_component* ReplicationComponent = Entity->GetComponentByType<verse::replication_component>())
		{
			ReplicationComponent->RemoveReplicatedData(InEntry.GetCancelable().GetObject());
		}
	}
}

void UEntityModifierStackImpl::AddInitialEntriesReplicatedData()
{
	const int32 NumEntries = GetNumStackEntries();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		const TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
		if (Entry.IsSet())
		{
			AddReplicatedData(Entry.GetValue());

			// Record initial entries so we dont consider them as 'replicated'
			ReplicatedEntries.Add(Entry.GetValue().GetCancelable().GetObject().Get());
		}
	}
}

void UEntityModifierStackImpl::NotifyInitialEntriesAdded()
{
	const int32 NumEntries = GetNumStackEntries();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		const TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
		if (Entry.IsSet())
		{
			NotifyEntryAdded(Entry.GetValue());
		}
	}
}

void UEntityModifierStackImpl::NotifyInitialEntriesRemoved()
{
	const int32 NumEntries = GetNumStackEntries();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		const TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
		if (Entry.IsSet())
		{
			NotifyEntryRemoved(Entry.GetValue());
		}
	}
}

void UEntityModifierStackImpl::OnAddedToWorld()
{
	NotifyInitialEntriesAdded();
}

void UEntityModifierStackImpl::OnRemoveFromWorld()
{
	NotifyInitialEntriesRemoved();
}

void UEntityModifierStackImpl::OnBeginSimulation()
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);

	UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(Entity, GetStack());

	AddInitialEntriesReplicatedData();

	// Call BeginSimulation on all modifiers
	const int32 NumEntries = GetNumStackEntries();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		const TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
		if (Entry.IsSet())
		{
			BeginSimulationForEntry(Entry.GetValue());
		}
	}
}

void UEntityModifierStackImpl::OnEndSimulation()
{
	// Call EndSimulation on all modifiers
	const int32 NumEntries = GetNumStackEntries();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		const TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
		if (Entry.IsSet())
		{
			EndSimulationForEntry(Entry.GetValue());
		}
	}

	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);

	UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(Entity, GetStack());
}

void UEntityModifierStackImpl::BeginSimulationForEntry(const FVerseModifierStackEntry& InEntry) const
{
	if (UEntityModifierBase* ModifierBase = Cast<UEntityModifierBase>(InEntry.GetModifier().GetObject().Get()))
	{
		ModifierBase->BeginSimulation();
	}
}

void UEntityModifierStackImpl::EndSimulationForEntry(const FVerseModifierStackEntry& InEntry) const
{
	if (UEntityModifierBase* ModifierBase = Cast<UEntityModifierBase>(InEntry.GetModifier().GetObject().Get()))
	{
		ModifierBase->EndSimulation();
	}
}