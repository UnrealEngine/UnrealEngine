// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseModifierStack.h"
#include "Verse.modifier_stack.gen.ipp"
#include "VerseModifier.h"
#include "VerseModifierStackEntry.h"
#include "VerseModifierStackImpl.h"
#include "UObject/CoreNet.h"
#include "UObject/CoreNetTypes.h"
#include "Cancelable.h"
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
				UObject* NewModifier = NewObject<UObject>(this, InClass, NAME_None, RF_Transactional | RF_Public);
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
				UObject* NewModifier = NewObject<UObject>(this, InClass, NAME_None, RF_Transactional | RF_Public);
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

void modifier_stack::CheckSorted() const
{
#if DO_CHECK
	const TArray<TNonNullPtr<modifier_stack_entry>>& EntriesRef = Entries.Get();
	const int32 NumEntries = EntriesRef.Num();
	for (int32 EntryIndex = 1; EntryIndex < NumEntries; ++EntryIndex)
	{
		const TNonNullPtr<modifier_stack_entry>& Entry = EntriesRef[EntryIndex];
		const TNonNullPtr<modifier_stack_entry>& PrevEntry = EntriesRef[EntryIndex - 1];
		check(RationalLessThan(PrevEntry->Position, Entry->Position) || Entry->Position == PrevEntry->Position);
	}
#endif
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

#if WITH_SERVER_CODE
void modifier_stack::CancelOnServer(TInterfaceInstance<verse::cancelable> InCancelable)
{
	verse::modifier_stack_entry* Entry = Cast<verse::modifier_stack_entry>(InCancelable.GetObject().Get());
	if (ensure(Entry))
	{
		RemoveEntryInternal(Entry);
	}
}
#endif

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

void modifier_stack::AddModifierByClass(UClass* ModifierClass, FVerseRational const& Position)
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
	AddModifierInternal(TInterfaceInstance<modifier>(ModifierObject), Position);
}

TInterfaceInstance<verse::cancelable> modifier_stack::AddModifierInternal(TInterfaceInstance<modifier> Modifier, FVerseRational Position)
{
	// Create new stack entry
	modifier_stack_entry* Entry = NewObject<modifier_stack_entry>(this);
	Entry->Stack.Init(this, Entry);
	Entry->Modifier.Init(TInterfaceInstance<modifier>(Modifier), Entry);
	Entry->Position.Init(Position, Entry);

	// First entry to be added, add and update range to equal entry position
	int32 AddedEntryIndex = INDEX_NONE;
	if (Entries.Get().IsEmpty())
	{
		Entries.Mutate(this, [Entry, &AddedEntryIndex](TArray<TNonNullPtr<modifier_stack_entry>>& InEntries)
		{
			InEntries.Add(Entry);
			AddedEntryIndex = 0;
		});
		FirstPosition.Set(Position, this);
		LastPosition.Set(Position, this);
	}
	else
	{
		// Add to head if this is earliest, update first position
		if (RationalLessThan(Position,  FirstPosition.Get()))
		{
			Entries.Mutate(this, [Entry, &AddedEntryIndex](TArray<TNonNullPtr<modifier_stack_entry>>& InEntries)
			{
				InEntries.Insert(Entry, 0);
				AddedEntryIndex = 0;
			});
			FirstPosition.Set(Position, this);
		}
		// Add to tail if this is latest, update last position
		else if (RationalLessThan(LastPosition.Get(), Position))
		{
			Entries.Mutate(this, [Entry, &AddedEntryIndex](TArray<TNonNullPtr<modifier_stack_entry>>& InEntries)
			{
				InEntries.Add(Entry);
				AddedEntryIndex = InEntries.Num() - 1;
			});
			LastPosition.Set(Position, this);
		}
		else
		{
			// Otherwise we are adding within the current range, so insert at the earliest location. No need to update range
			Entries.Mutate(this, [Entry, &AddedEntryIndex](TArray<TNonNullPtr<modifier_stack_entry>>& InEntries)
			{
				const int32 NumEntries = InEntries.Num();
				for (int32 EntryIndex = 1; EntryIndex < NumEntries && AddedEntryIndex == INDEX_NONE; ++EntryIndex)
				{
					const TNonNullPtr<modifier_stack_entry>& OtherEntry = InEntries[EntryIndex];
					if (RationalLessThan(Entry->Position, OtherEntry->Position))
					{
						InEntries.Insert(Entry, EntryIndex);
						AddedEntryIndex = EntryIndex;
						break;
					}
				}

				if(AddedEntryIndex == INDEX_NONE)
				{
					InEntries.Add(Entry);
					AddedEntryIndex = InEntries.Num() - 1;
				}
			});
		}
	}

	CheckSorted();
	check(AddedEntryIndex != INDEX_NONE);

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
		// Recalculate bounds if we mutated the array
		if (Entries.Get().Num() == 0)
		{
			FirstPosition.Set(FVerseRational(), this);
			LastPosition.Set(FVerseRational(), this);
		}
		else
		{
			FirstPosition.Set(Entries.Get()[0]->Position, this);
			LastPosition.Set(Entries.Get().Last()->Position, this);
		}

		CheckSorted();

		NotifyEntryRemoved(EntryToRemove, ENotifyChanged::NotifyModifiersChanged);
	}
}

bool modifier_stack::RationalLessThan(const FVerseRational& A, const FVerseRational& B)
{
	// Rationals are not stored reduced+normalized as if an API exists where the position can be queried
	// it will be confusing when accessing a .Numerator and .Denominator and the values not equaling to the value
	// the modifier was added with.
	// Normalizing is required else the sign can flip the result.
	const FVerseRational AReduced = A.ReduceAndNormalizeSigns();
	const FVerseRational BReduced = B.ReduceAndNormalizeSigns();

	if (AReduced.Denominator == BReduced.Denominator)
	{
		return AReduced.Numerator < BReduced.Numerator;
	}
	return AReduced.Numerator * BReduced.Denominator < BReduced.Numerator * AReduced.Denominator;
}

void modifier_stack::NotifyModifierResourcesReady()
{
	bool bChanged = false;
	const int32 NumEntries = Entries.Get().Num();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
		if (Entry.IsSet() && Entry->GetEntry()->ImplNotifyState != EModifierStackEntryImplNotifyState::Added)
		{
			if (IVerseModifierImplInterface* ModifierImpl = Cast<IVerseModifierImplInterface>(Entry->GetModifier().GetObject().Get()))
			{
				if (ModifierImpl->RequestResourcesReady())
				{
					bChanged |= NotifyEntryAdded(Entry->GetEntry(), ENotifyChanged::DoNotNotifyModifiersChanged);
				}
			}
		}
	}

	UVerseModifierStackImpl* StackImpl = GetImpl();
	if (StackImpl && bChanged)
	{
		StackImpl->OnModifiersChanged();
	}
}

bool modifier_stack::NotifyEntryAdded(TNonNullPtr<verse::modifier_stack_entry> InEntry, ENotifyChanged InNotifyModifiersChanged)
{
	bool bStackChanged = false;

	UVerseModifierStackImpl* StackImpl = GetImpl();

	if (InEntry->Modifier.Get().GetObject().IsInitialized())
	{
		if (IVerseModifierImplInterface* ModifierImpl = Cast<IVerseModifierImplInterface>(InEntry->Modifier->GetObject().Get()))
		{
			if (InEntry->ImplNotifyState == EModifierStackEntryImplNotifyState::None)
			{
				ModifierImpl->BindToStack(CastChecked<modifier_stack>(this), InEntry.Get());
				InEntry->ImplNotifyState = EModifierStackEntryImplNotifyState::BoundToStack;
			}

			if (InEntry->ImplNotifyState == EModifierStackEntryImplNotifyState::BoundToStack)
			{
				if (ModifierImpl->RequestResourcesReady())
				{
					if (StackImpl)
					{
						StackImpl->OnModifierAdded(FVerseModifierStackEntry(CastChecked<modifier_stack>(this), InEntry, InEntry->Modifier.Get().GetObject()));
						bStackChanged = true;
					}

					ModifierImpl->OnModifierAdded();
					InEntry->ImplNotifyState = EModifierStackEntryImplNotifyState::Added;
				}
			}
		}
		else
		{
			// No modifier impl, just notify the stack
			if (StackImpl)
			{
				StackImpl->OnModifierAdded(FVerseModifierStackEntry(CastChecked<modifier_stack>(this), InEntry, InEntry->Modifier.Get().GetObject()));
				bStackChanged = true;
			}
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

	if (InEntry->Modifier.Get().GetObject().IsInitialized())
	{
		if (IVerseModifierImplInterface* ModifierImpl = Cast<IVerseModifierImplInterface>(InEntry->Modifier->GetObject().Get()))
		{
			if (InEntry->ImplNotifyState == EModifierStackEntryImplNotifyState::Added)
			{
				ModifierImpl->OnModifierRemoved();
				InEntry->ImplNotifyState = EModifierStackEntryImplNotifyState::BoundToStack;
			}
			
			if (InEntry->ImplNotifyState == EModifierStackEntryImplNotifyState::BoundToStack)
			{
				ModifierImpl->UnbindFromStack();
				InEntry->ImplNotifyState = EModifierStackEntryImplNotifyState::None;
			}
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
