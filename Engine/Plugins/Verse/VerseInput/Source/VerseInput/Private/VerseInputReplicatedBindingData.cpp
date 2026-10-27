// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseInputReplicatedBindingData.h"

#include "VerseInputReplicatedDataComponent.h"

FVerseReplicatedInputBindingData::FVerseReplicatedInputBindingData(const UInputAction* InAction, const ETriggerEvent InEvents)
		: BoundAction(InAction)
		, BoundEventTypesInt(static_cast<uint32>(InEvents))
{
	
}

void FVerseReplicatedInputBindingData::PreReplicatedRemove(const struct FVerseReplicatedInputBindingDataArray& InArraySerializer)
{
	if (UVerseReplicatedInputDataComponent* Owner = InArraySerializer.GetOwner())
	{
		Owner->Client_NotifyRemoveBindingsToAction(BoundAction);	
	}
}

void FVerseReplicatedInputBindingData::PostReplicatedAdd(const struct FVerseReplicatedInputBindingDataArray& InArraySerializer)
{
	if (UVerseReplicatedInputDataComponent* Owner = InArraySerializer.GetOwner())
	{
		const ETriggerEvent AdjustedTriggerEvent = static_cast<ETriggerEvent>(BoundEventTypesInt);

		Owner->Client_NotifyBindingsChangedToAction(BoundAction, AdjustedTriggerEvent);
	}
}

void FVerseReplicatedInputBindingData::PostReplicatedChange(const struct FVerseReplicatedInputBindingDataArray& InArraySerializer)
{
	if (UVerseReplicatedInputDataComponent* Owner = InArraySerializer.GetOwner())
	{
		const ETriggerEvent AdjustedTriggerEvent = static_cast<ETriggerEvent>(BoundEventTypesInt);

		Owner->Client_NotifyBindingsChangedToAction(BoundAction, AdjustedTriggerEvent);
	}
}

FVerseReplicatedInputBindingDataArray::FVerseReplicatedInputBindingDataArray()
{
	SetDeltaSerializationEnabled(true);
}

bool FVerseReplicatedInputBindingDataArray::NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
{
	return FFastArraySerializer::FastArrayDeltaSerialize<FVerseReplicatedInputBindingData, FVerseReplicatedInputBindingDataArray>(Entries, DeltaParms, *this);
}

void FVerseReplicatedInputBindingDataArray::RemoveAllEntries()
{
	Entries.Reset();
	MarkArrayDirty();
}

int32 FVerseReplicatedInputBindingDataArray::RemoveAllEntriesForAction(const UInputAction* ActionToRemove)
{
	const int32 NumRemoved = Entries.RemoveAll([ActionToRemove](const FVerseReplicatedInputBindingData& Data)
		{
			return Data.BoundAction == ActionToRemove;
		});
	
	if (NumRemoved > 0)
	{
		// When elements get removed we need to mark the entire array dirty
		MarkArrayDirty();
	}

	return NumRemoved;
}

void FVerseReplicatedInputBindingDataArray::AddEntryForAction(const UInputAction* ActionToAdd, const ETriggerEvent InEvents)
{
	FVerseReplicatedInputBindingData* ExistingData = Entries.FindByPredicate([ActionToAdd](const FVerseReplicatedInputBindingData& Data)
	{
		return Data.BoundAction == ActionToAdd;
	});

	const uint32 AdjustedFlagsToUint = static_cast<uint32>(InEvents);
	
	// If we already have binding data about this input action then we can check if it has changed
	if (ExistingData)
	{
		// We only want to mark the replicated array as dirty if the event types have changed.
		if (ExistingData->BoundEventTypesInt != AdjustedFlagsToUint)
		{
			// Update the replicated array data...
			ExistingData->BoundEventTypesInt = AdjustedFlagsToUint;

			// ... mark this specific item as dirty
			MarkItemDirty(*ExistingData);
		}
	}
	// Otherwise, this is some new binding data and we can add it to the array
	else
	{
		FVerseReplicatedInputBindingData& NewEntry = Entries.Emplace_GetRef(FVerseReplicatedInputBindingData(ActionToAdd, InEvents));
		MarkItemDirty(NewEntry);
	}
}

void FVerseReplicatedInputBindingDataArray::SetTriggerEventsForAction(const UInputAction* Action, const ETriggerEvent InEvents)
{
	if (!Action)
	{
		return;
	}

	// If the events have values then we want to add/modify it
	if (InEvents != ETriggerEvent::None)
	{
		AddEntryForAction(Action, InEvents);
	}
	// Otherwise, there are no bindings so we can remove it from the replicated list
	else
	{
		RemoveAllEntriesForAction(Action);
	}
}

void FVerseReplicatedInputBindingDataArray::SetOwner(UVerseReplicatedInputDataComponent* InOwner)
{
	if (Owner != InOwner && InOwner != nullptr)
	{
		Owner = InOwner;	
	}
}

UVerseReplicatedInputDataComponent* FVerseReplicatedInputBindingDataArray::GetOwner() const
{
	return Owner;
}

const TArray<FVerseReplicatedInputBindingData>& FVerseReplicatedInputBindingDataArray::GetBindings() const
{
	return Entries;
}