// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseModifierStackImpl.h"

#include "IVerseModifierImplInterface.h"
#include "VerseModifier.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackEntry.h"

TOptional<TInterfaceInstance<verse::modifier>> FVerseModifierStackEntry::OverrideModifierForNetworking(TInterfaceInstance<verse::modifier> InModifier, UObject* InOuter)
{
	TInterfaceInstance<verse::modifier> NewReplicatedModifier = InModifier;

	// @todo: Need a new API method from network to know if this object is already network referable
	// Right now lets just assume it is not
	{
		// To add replicated data, we need to own the object.
		if (!InModifier.GetObject()->IsIn(InOuter))
		{
			NewReplicatedModifier = StaticDuplicateObject(InModifier.GetObject(), InOuter);
			NewReplicatedModifier.GetObject()->ClearFlags(RF_WasLoaded);
			return TOptional<TInterfaceInstance<verse::modifier>>(NewReplicatedModifier.GetObject());
		}
	}
	return TOptional<TInterfaceInstance<verse::modifier>>();
}

void FVerseModifierStackEntry::OverrideModifierForNetworking() const
{
	TOptional<TInterfaceInstance<verse::modifier>> OverridenModifier = OverrideModifierForNetworking(Modifier, Entry);
	if (OverridenModifier.IsSet())
	{
		Modifier = OverridenModifier.GetValue();
		Entry->Modifier.Init(TInterfaceInstance<verse::modifier>(OverridenModifier.GetValue().GetObject()), Entry);
	}
}

int32 UVerseModifierStackImpl::GetNumStackEntries() const
{
	return StackPrivate->GetNumStackEntries();
}

TOptional<FVerseModifierStackEntry> UVerseModifierStackImpl::GetStackEntry(int32 InIndex) const
{
	return StackPrivate->GetStackEntry(InIndex);
}

void UVerseModifierStackImpl::NotifyEntryAdded(const FVerseModifierStackEntry& InEntry) const
{
	StackPrivate->NotifyEntryAdded(CastChecked<verse::modifier_stack_entry>(InEntry.GetCancelable().GetObject().Get()), verse::modifier_stack::ENotifyChanged::NotifyModifiersChanged);
}

void UVerseModifierStackImpl::NotifyEntryRemoved(const FVerseModifierStackEntry& InEntry) const
{
	StackPrivate->NotifyEntryRemoved(CastChecked<verse::modifier_stack_entry>(InEntry.GetCancelable().GetObject().Get()), verse::modifier_stack::ENotifyChanged::NotifyModifiersChanged);
}

TNonNullPtr<verse::modifier_stack> UVerseModifierStackImpl::GetStack() const
{
	return StackPrivate;
}

void UVerseModifierStackImpl::OnEntriesReplicated()
{
	bool bChanged = false;

	// Diff what we have added/lost
	const TArray<TNonNullPtr<verse::modifier_stack_entry>>& Entries = StackPrivate->Entries.Get();

	// Call OnModifierAdded when we havent seen this entry before
	for (TNonNullPtr<verse::modifier_stack_entry> Entry : Entries)
	{
		if (Entry.IsInitialized() && !ReplicatedEntries.Contains(Entry))
		{
			bChanged |= StackPrivate->NotifyEntryAdded(Entry, verse::modifier_stack::ENotifyChanged::DoNotNotifyModifiersChanged);
		}
	}

	// Call OnModifierRemoved when we no longer have an entry that we had before
	for (TObjectPtr<UObject> ReplicatedEntryObject : ReplicatedEntries)
	{
		TNonNullPtr<verse::modifier_stack_entry> ReplicatedEntry = CastChecked<verse::modifier_stack_entry>(ReplicatedEntryObject);
		if (!Entries.Contains(ReplicatedEntry))
		{
			bChanged |= StackPrivate->NotifyEntryRemoved(ReplicatedEntry,  verse::modifier_stack::ENotifyChanged::DoNotNotifyModifiersChanged);
		}
	}

	// Replace replicated entries array
	ReplicatedEntries.SetNum(0, EAllowShrinking::No);
	ReplicatedEntries.Reserve(Entries.Num());
	for (TNonNullPtr<verse::modifier_stack_entry> Entry : Entries)
	{
		if (Entry.IsInitialized())
		{
			ReplicatedEntries.Add(Entry);
		}
	}

	BumpStructureGeneration();

	if (bChanged)
	{
		OnModifiersChanged();
	}
}
