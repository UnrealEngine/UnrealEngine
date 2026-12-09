// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityModifierStackImpl.h"

#include "Entity.h"
#include "EntityModifierBase.h"
#include "SceneGraphNetAPI.h"

void UEntityModifierStackImpl::AddReplicatedData(const FVerseModifierStackEntry& InEntry) const
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	if(Entity && Entity->IsInitialized())
	{
		UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(Entity, InEntry.GetCancelable().GetObject());
	}
}

void UEntityModifierStackImpl::RemoveReplicatedData(const FVerseModifierStackEntry& InEntry) const
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	if(Entity && Entity->IsInitialized())
	{
		UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(Entity, InEntry.GetCancelable().GetObject());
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
}

void UEntityModifierStackImpl::OnEndSimulation()
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);

	UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(Entity, GetStack());
}
