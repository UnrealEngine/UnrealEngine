// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseModifierStack.h"
#include "Verse.modifier_stack.gen.ipp"
#include "VerseModifier.h"
#include "VerseModifierStackEntry.h"
#include "VerseModifierStackImpl.h"
#include "UObject/CoreNet.h"
#include "UObject/CoreNetTypes.h"
#include "IVerseModifierImplInterface.h"
#include "UObject/OverridableManager.h"

namespace verse
{

MODIFIER_STACK_IMPL();

#if WITH_EDITOR
void modifier_stack::SetupNewModifiersForEditor(UClass* InClass)
{
	check(InClass->ImplementsInterface(verse::modifier::StaticClass()));

	Entries.Mutate(this, [this, InClass](TArray<TNonNullPtr<modifier_stack_entry>>& InEntries)
	{
		for (TNonNullPtr<modifier_stack_entry> Entry : InEntries)
		{
			if (!Entry->Modifier.Get().GetObject().IsInitialized())
			{
				Entry->Modify();
				// Inherit RF_Public/RF_ArchetypeObject like entities and components do. RF_Public propagates to instanced subobjects, and entities must not be public unless they're archetypes.
				UObject* NewModifier = NewObject<UObject>(this, InClass, NAME_None, RF_Transactional | GetMaskedFlags(RF_Public | RF_ArchetypeObject));
				Entry->Modifier.Init(TInterfaceInstance<modifier>(NewModifier), Entry);
				Entry->Stack.Init(this, Entry);
				if (FOverridableManager::Get().IsEnabled(NewModifier))
				{
					FOverridableManager::Get().OverrideAllObjectProperties(NewModifier);
				}
			}
		}
	});
}

void modifier_stack::EditModifierForEditor(TNonNullPtr<modifier_stack_entry> InEntry, UClass* InClass)
{
	check(InClass->ImplementsInterface(verse::modifier::StaticClass()));
	
	Entries.Mutate(this, [this, InClass, InEntry](TArray<TNonNullPtr<modifier_stack_entry>>& InEntries)
	{
		for (TNonNullPtr<modifier_stack_entry> Entry : InEntries)
		{
			if (Entry == InEntry)
			{
				Entry->Modify();
				UObject* NewModifier = NewObject<UObject>(this, InClass, NAME_None, RF_Transactional | GetMaskedFlags(RF_Public | RF_ArchetypeObject));
				Entry->Modifier.Init(TInterfaceInstance<modifier>(NewModifier), Entry);
				if (FOverridableManager::Get().IsEnabled(NewModifier))
				{
					FOverridableManager::Get().OverrideAllObjectProperties(NewModifier);
				}
			}
		}
	});
}
#endif

bool modifier_stack::IsSupportedForNetworking() const
{
	return true;
}

UVerseModifierStackImpl* modifier_stack::GetImpl() const
{
	// Lazily create impl if we have a valid class
	if (Impl == nullptr && ImplClass != nullptr)
	{
		modifier_stack* MutableThis = const_cast<modifier_stack*>(this);
		Impl = NewObject<UVerseModifierStackImpl>(MutableThis, ImplClass.Get(), NAME_None, RF_Transient);
		Impl->StackPrivate = CastChecked<modifier_stack>(MutableThis);
	}
	return Impl;
}

void modifier_stack::OnRep_Entries()
{
	if (UVerseModifierStackImpl* StackImpl = GetImpl())
	{
		StackImpl->OnEntriesReplicated();
	}
}

int32 modifier_stack::GetNumStackEntries() const
{
	return Entries.Get().Num();
}

void modifier_stack::AddModifierByClass(UClass* ModifierClass)
{
	// NOT a general-purpose way to add modifiers, do not reuse this! It exists solely for the
	// temporary skeletal-mesh default-modifier seeding bridge, which rebuilds a stack from persisted
	// descriptor data. Expected to be made editor-only once virtual_class removes the runtime seeding bridge.
	if (!ensureMsgf(ModifierClass != nullptr && ModifierClass->ImplementsInterface(verse::modifier::StaticClass()),
			TEXT("AddModifierByClass: '%s' is null or does not implement verse::modifier"), *GetNameSafe(ModifierClass)))
	{
		return;
	}
	UObject* ModifierObject = NewObject<UObject>(this, ModifierClass, NAME_None, RF_Transactional);
	AddModifierInternal(TInterfaceInstance<modifier>(ModifierObject));
}

TInterfaceInstance<verse::cancelable> modifier_stack::AddModifierInternal(TInterfaceInstance<modifier> Modifier)
{
	return AddModifierAtIndex(Modifier, INDEX_NONE);
}

TInterfaceInstance<verse::cancelable> modifier_stack::AddModifierToStart(TInterfaceInstance<modifier> Modifier)
{
	return AddModifierAtIndex(Modifier, 0);
}

TInterfaceInstance<verse::cancelable> modifier_stack::AddModifierAtIndex(TInterfaceInstance<modifier> Modifier, int32 InsertIndex)
{
	// Create new stack entry
	modifier_stack_entry* Entry = NewObject<modifier_stack_entry>(this);
	Entry->Stack.Init(this, Entry);
	Entry->Modifier.Init(TInterfaceInstance<modifier>(Modifier), Entry);

	Entries.Mutate(this, [Entry, InsertIndex](TArray<TNonNullPtr<modifier_stack_entry>>& InEntries)
	{
		if (InsertIndex == INDEX_NONE)
		{
			InEntries.Add(Entry);
		}
		else
		{
			InEntries.Insert(Entry, InsertIndex);
		}
	});

	NotifyEntryAdded(Entry, ENotifyChanged::NotifyModifiersChanged);

	return Entry;
}

void modifier_stack::RemoveEntryInternal(TNonNullPtr<modifier_stack_entry> EntryToRemove)
{
	// Remove entry if present
	int32 RemovedEntryIndex = INDEX_NONE;
	Entries.Mutate(this, [EntryToRemove, &RemovedEntryIndex](TArray<TNonNullPtr<modifier_stack_entry>>& InStack)
	{
		RemovedEntryIndex = InStack.IndexOfByKey(EntryToRemove);
		if (RemovedEntryIndex != INDEX_NONE)
		{
			InStack.RemoveAt(RemovedEntryIndex);
		}
	});

	if (RemovedEntryIndex != INDEX_NONE)
	{
		NotifyEntryRemoved(EntryToRemove, ENotifyChanged::NotifyModifiersChanged);
	}
}

bool modifier_stack::NotifyEntryAdded(TNonNullPtr<verse::modifier_stack_entry> InEntry, ENotifyChanged InNotifyModifiersChanged)
{
	bool bStackChanged = false;

	UVerseModifierStackImpl* StackImpl = GetImpl();
	if (StackImpl)
	{
		StackImpl->BumpStructureGeneration();
	}

	if (InEntry->Modifier.Get().GetObject().IsInitialized())
	{
		if (InEntry->ImplNotifyState == EModifierStackEntryImplNotifyState::None)
		{
			if (StackImpl)
			{
				StackImpl->OnModifierAdded(FVerseModifierStackEntry(CastChecked<modifier_stack>(this), InEntry, InEntry->Modifier.Get().GetObject()));
				bStackChanged = true;
			}

			if (IVerseModifierImplInterface* ModifierImpl = Cast<IVerseModifierImplInterface>(InEntry->Modifier->GetObject().Get()))
			{
				ModifierImpl->OnModifierAdded();
			}

			InEntry->ImplNotifyState = EModifierStackEntryImplNotifyState::Added;
		}
	}

	if (StackImpl && InNotifyModifiersChanged == ENotifyChanged::NotifyModifiersChanged && bStackChanged)
	{
		StackImpl->OnModifiersChanged();
	}

	return bStackChanged;
}

bool modifier_stack::NotifyEntryRemoved(TNonNullPtr<verse::modifier_stack_entry> InEntry, ENotifyChanged InNotifyModifiersChanged)
{
	bool bStackChanged = false;
	UVerseModifierStackImpl* StackImpl = GetImpl();
	if (StackImpl)
	{
		StackImpl->BumpStructureGeneration();
	}

	if (InEntry->Modifier.Get().GetObject().IsInitialized())
	{
		if (InEntry->ImplNotifyState == EModifierStackEntryImplNotifyState::Added)
		{
			if (IVerseModifierImplInterface* ModifierImpl = Cast<IVerseModifierImplInterface>(InEntry->Modifier->GetObject().Get()))
			{
				ModifierImpl->OnModifierRemoved();
			}
			InEntry->ImplNotifyState = EModifierStackEntryImplNotifyState::None;
		}

		if (StackImpl)
		{
			StackImpl->OnModifierRemoved(FVerseModifierStackEntry(CastChecked<modifier_stack>(this), InEntry, InEntry->Modifier.Get().GetObject()));
			bStackChanged = true;
		}
	}

	if (StackImpl && InNotifyModifiersChanged == ENotifyChanged::NotifyModifiersChanged && bStackChanged)
	{
		StackImpl->OnModifiersChanged();
	}
	
	return bStackChanged;
}

TOptional<FVerseModifierStackEntry> modifier_stack::GetStackEntry(int32 InIndex) const
{
	if (Entries.Get().IsValidIndex(InIndex) && Entries.Get()[InIndex].IsInitialized())
	{
		TNonNullPtr<verse::modifier_stack_entry> Entry = Entries.Get()[InIndex];
		if (IsValid(Entry.Get()) && Entry->Modifier.Get().GetObject().IsInitialized())
		{
			UObject* ModifierObject = Entry->Modifier.Get().GetObject();
			if (IsValid(ModifierObject) && ModifierObject->Implements<verse::modifier>())
			{
				return FVerseModifierStackEntry(this, Entry, ModifierObject);
			}
		}
	}
	return TOptional<FVerseModifierStackEntry>();
}

}
