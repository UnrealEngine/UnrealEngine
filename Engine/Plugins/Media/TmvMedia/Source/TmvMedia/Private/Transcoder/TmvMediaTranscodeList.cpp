// Copyright Epic Games, Inc. All Rights Reserved.

#include "Transcoder/TmvMediaTranscodeList.h"

#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TmvMediaTranscodeList)

FTmvMediaTranscodeListItem UTmvMediaTranscodeList::InvalidItem;

namespace UE::TmvMedia::Transcode
{
	const UScriptStruct* GetDefaultEncoderOptionsStruct()
	{
		// Preferred default encoder options is APV.
		const UScriptStruct* BaseStruct = FTmvMediaEncoderOptions::StaticStruct();

		const UScriptStruct* FoundStruct = nullptr;
		
		for (const UScriptStruct* CurrentStruct : TObjectRange<UScriptStruct>())
		{
			if (CurrentStruct != BaseStruct && CurrentStruct->IsChildOf(BaseStruct))
			{
				if (CurrentStruct->GetName().Contains(TEXT("apv")))
				{
					FoundStruct = CurrentStruct;
					break;
				}
				if (FoundStruct == nullptr)
				{
					FoundStruct = CurrentStruct;
				}
			}
		}

		return FoundStruct;
	}
}

void UTmvMediaTranscodeList::InsertItemAt(int32 InItemIndex, const FTmvMediaTranscodeListItem* InItem)
{
	// Invalid index.
	if (InItemIndex < 0)
	{
		return;
	}
	
	FTmvMediaTranscodeListItem NewItem;
	if (InItem)
	{
		NewItem.Name = InItem->Name + TEXT("_Dup");
		NewItem.Settings = InItem->Settings;
		NewItem.EncoderOptions = InItem->EncoderOptions;
	}
	else
	{
		NewItem.Name = FString::Printf(TEXT("JobItem_%d"), InItemIndex);
		if (const UScriptStruct* SelectedStruct = UE::TmvMedia::Transcode::GetDefaultEncoderOptionsStruct())
		{
			NewItem.EncoderOptions.InitializeAsScriptStruct(SelectedStruct);
		}
	}
	
	NewItem.Id = FGuid::NewGuid();

	if (InItemIndex >= Items.Num())
	{
		Items.Add(MoveTemp(NewItem));
		OnItemEvent.Broadcast(this, FTmvMediaTranscodeListItemEventArgs{ETmvMediaTranscodeListItemEventType::ItemsAdded, {Items.Num()-1}});
	}
	else
	{
		Items.Insert(MoveTemp(NewItem), InItemIndex);
		OnItemEvent.Broadcast(this, FTmvMediaTranscodeListItemEventArgs{ETmvMediaTranscodeListItemEventType::ItemsAdded, {InItemIndex}});
	}
}
	
bool UTmvMediaTranscodeList::RemoveItemAt(int32 InItemIndex)
{
	if (Items.IsValidIndex(InItemIndex))
	{
		Items.RemoveAt(InItemIndex);
		OnItemEvent.Broadcast(this, FTmvMediaTranscodeListItemEventArgs{ETmvMediaTranscodeListItemEventType::ItemsRemoved, {InItemIndex}});
		return true;
	}
	return false;
}

void UTmvMediaTranscodeList::RemoveItems(TConstArrayView<int32> InItemIndices)
{
	// We need to remove the items starting from the highest index for the
	// removal to not change indices that are not yet removed.

	TArray<int32> SortedIndices;
	SortedIndices.Append(InItemIndices);
	Algo::Sort(SortedIndices);

	// Extra safety: Remove duplicate indices to prevent accidental extra deletions.
	SortedIndices.SetNum(Algo::Unique(SortedIndices));

	TArray<int32> RemovedIndices;
	RemovedIndices.Reserve(SortedIndices.Num());

	for (int32 Index : ReverseIterate(SortedIndices))
	{
		if (Items.IsValidIndex(Index))
		{
			Items.RemoveAt(Index);
			RemovedIndices.Add(Index);
		}
	}
	
	if (!RemovedIndices.IsEmpty())
	{
		FTmvMediaTranscodeListItemEventArgs ItemEventArgs;
		ItemEventArgs.Type = ETmvMediaTranscodeListItemEventType::ItemsRemoved;
		ItemEventArgs.ItemIndices = MoveTemp(RemovedIndices);
		OnItemEvent.Broadcast(this, ItemEventArgs);
	}
}

bool UTmvMediaTranscodeList::ReorderItems(int32 InFromIndex, int32 InToIndex)
{
	if (!Items.IsValidIndex(InFromIndex) || InToIndex < 0)
	{
		return false;
	}

	FTmvMediaTranscodeListItem ItemToMove = Items[InFromIndex];

	int32 MovedIndex;
	
	if (InToIndex >= Items.Num())
	{
		Items.Add(MoveTemp(ItemToMove));
		MovedIndex = Items.Num() - 1;
	}
	else
	{
		Items.Insert(MoveTemp(ItemToMove), InToIndex);
		MovedIndex = InToIndex;
	}
	
	if (MovedIndex > InFromIndex)
	{
		--MovedIndex;
		Items.RemoveAt(InFromIndex);
	}
	else
	{
		Items.RemoveAt(InFromIndex+1);
	}

	FTmvMediaTranscodeListItemEventArgs ItemEventArgs;
	ItemEventArgs.Type = ETmvMediaTranscodeListItemEventType::ItemsReordered;
	ItemEventArgs.ItemIndices.Add(MovedIndex);
	OnItemEvent.Broadcast(this, ItemEventArgs);
	return true;
}

void UTmvMediaTranscodeList::PostLoad()
{
	Super::PostLoad();
	
	for (FTmvMediaTranscodeListItem& Item : Items)
	{
		if (!Item.Id.IsValid())
		{
			Item.Id = FGuid::NewGuid();
		}
	}
}

#if WITH_EDITOR
void UTmvMediaTranscodeList::PostEditUndo()
{
	Super::PostEditUndo();

	// Trigger a ui refresh
	GetOnItemEvent().Broadcast(this, {ETmvMediaTranscodeListItemEventType::ItemsModified, {}});
}
#endif


