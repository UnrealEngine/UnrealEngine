// Copyright Epic Games, Inc. All Rights Reserved.

#include "VariablesOutlinerHierarchy.h"

#include "AnimNextRigVMAsset.h"
#include "ISceneOutlinerMode.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "VariablesOutlinerCategoryItem.h"
#include "VariablesOutlinerStructSharedVariablesItem.h"
#include "VariablesOutlinerMode.h"
#include "VariablesOutlinerEntryItem.h"
#include "Common/Outliner/OutlinerAssetItem.h"
#include "Common/Outliner/SCommonOutliner.h"
#include "Entries/AnimNextSharedVariablesEntry.h"
#include "Entries/AnimNextRigVMAssetEntry.h"
#include "Entries/AnimNextVariableEntry.h"
#include "Variables/SVariablesView.h"
#include "Variables/AnimNextSharedVariables.h"

namespace UE::UAF::Editor
{

FVariablesOutlinerHierarchy::FVariablesOutlinerHierarchy(ISceneOutlinerMode* Mode)
	: FOutlinerHierarchy(Mode)
{
}

FSceneOutlinerTreeItemPtr FVariablesOutlinerHierarchy::FindOrCreateParentItem(const ISceneOutlinerTreeItem& Item, const TMap<FSceneOutlinerTreeItemID, FSceneOutlinerTreeItemPtr>& Items, bool bCreate)
{
	uint32 ParentHash = INDEX_NONE;
	FSoftObjectPath OwnerPath;
	FStringView CategoryPath;
	
	if (const FVariablesOutlinerEntryItem* EntryItem = Item.CastTo<FVariablesOutlinerEntryItem>())
	{
		const UAnimNextSharedVariablesEntry* SharedVariablesEntry = EntryItem->WeakSharedVariablesEntry.Get();
		
		if(SharedVariablesEntry != nullptr)
		{
			OwnerPath = SharedVariablesEntry->GetObjectPath();
		}
		else
		{
			UAnimNextRigVMAssetEntry* Entry = EntryItem->WeakEntry.Get();
			if (Entry == nullptr)
			{
				return nullptr;
			}

			UAnimNextRigVMAsset* Asset = Entry->GetTypedOuter<UAnimNextRigVMAsset>();
			if (Asset == nullptr)
			{
				return nullptr;
			}

			TSoftObjectPtr<UAnimNextRigVMAsset> SoftObjectPtr(Asset);
			OwnerPath = Asset;
			
		}

		uint32 CategoryHash = INDEX_NONE;

		// Now we have the parent asset hash, determine if we need to be child-ed to a category
		if (UAnimNextVariableEntry* VariableEntry = EntryItem->WeakEntry.Get())
		{
			if (!VariableEntry->GetVariableCategory().IsEmpty())
			{
				CategoryPath = VariableEntry->GetVariableCategory();
				CategoryHash = GetTypeHash(CategoryPath);
			}
		}

		check(OwnerPath.IsValid());
		ParentHash = CategoryHash != INDEX_NONE ? HashCombine(GetTypeHash(OwnerPath), CategoryHash) : GetTypeHash(OwnerPath);
	}

	if (const FVariablesOutlinerCategoryItem* CategoryItem = Item.CastTo<FVariablesOutlinerCategoryItem>())
	{
		if (UAnimNextRigVMAsset* Asset = CategoryItem->WeakOwner.Get())
		{
			OwnerPath = Asset;
			const uint32 AssetHash = GetTypeHash(OwnerPath);
			const FStringView ParentCategory = CategoryItem->ParentCategoryName;
			CategoryPath = ParentCategory;
			ParentHash = ParentCategory.Len() ? HashCombine(AssetHash, GetTypeHash(ParentCategory)) : AssetHash;
		}
	}

	if (const FSceneOutlinerTreeItemPtr* ParentItem = Items.Find(ParentHash))
	{
		return *ParentItem;
	}

	TSoftObjectPtr<UAnimNextRigVMAsset> SoftAsset = Cast<UAnimNextRigVMAsset>(OwnerPath.ResolveObject());

	if (!CategoryPath.IsEmpty())
	{
		UAnimNextRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData(SoftAsset.Get());
		const int32 CategoryIndex = EditorData->VariableAndFunctionCategories.IndexOfByKey(CategoryPath);
		ensure(CategoryIndex != INDEX_NONE);
		
		FStringView ParentCategoryName;
		FStringView SubCategoryName;

		int32 Index = INDEX_NONE;
		if (CategoryPath.FindLastChar('|', Index))
		{
			ParentCategoryName = CategoryPath.Left(Index);
			SubCategoryName = CategoryPath.RightChop(Index+1);
		}
		else
		{
			SubCategoryName = CategoryPath;
		}
		
		return Mode->CreateItemFor<FVariablesOutlinerCategoryItem>(FOutlinerCategoryItem::FItemData{UncookedOnly::FUtils::GetAsset<UAnimNextRigVMAsset>(EditorData), CategoryIndex, SubCategoryName, ParentCategoryName, CategoryPath}, bCreate);
	}
	else if (OwnerPath.IsValid())
	{
		TArray<const FSoftObjectPath> SharedVariableSourcePaths;
		
		const UScriptStruct* Struct = Cast<UScriptStruct>(OwnerPath.ResolveObject());

		if (SoftAsset.IsValid())
		{
			RetrieveSharedAssetPaths(SoftAsset, SharedVariableSourcePaths);
			const FSceneOutlinerTreeItemPtr AssetItem = Mode->CreateItemFor<FOutlinerAssetItem>(FOutlinerAssetItem::FItemData{SoftAsset, 0, SharedVariableSourcePaths}, bCreate);
			
			UE_CLOG(GOutputHierarchyDebugInformationCvar.GetValueOnAnyThread(), LogAnimation, Warning, TEXT("* FOutlinerAssetItem: %s %i"), *SoftAsset.GetAssetName(), 0);
			return AssetItem;
		}
		else if (Struct)
		{
			return Mode->CreateItemFor<FVariablesOutlinerStructSharedVariablesItem>(Struct, bCreate);
		}
	}

	return nullptr;
}

void FVariablesOutlinerHierarchy::CreateItemsForAsset(const UAnimNextRigVMAssetEditorData* EditorData, TArray<FSceneOutlinerTreeItemPtr>& OutItems) const
{
	TArray<FSceneOutlinerTreeItemPtr> ParentItems;
	EditorData->ForEachEntryOfType<UAnimNextSharedVariablesEntry>([this, /*&OutSharedVariableSourcePaths,*/ &ParentItems, /*Depth,*/ &OutItems](UAnimNextSharedVariablesEntry* InSharedVariablesEntry)
	{
		SCommonOutliner* Outliner = static_cast<FCommonOutlinerMode* const>(Mode)->GetOutliner();

		switch (InSharedVariablesEntry->Type)
		{
		case EAnimNextSharedVariablesType::Asset:
			{
				if (const UAnimNextSharedVariables* SharedVariables = InSharedVariablesEntry->GetAsset())
				{
					// Would have expected shared variable (assets) to be part of the outer export chain, so should have been handled as regular assets.
					if (!Outliner->GetAssetsView().Contains(SharedVariables))
					{	
						TArray<const FSoftObjectPath> SharedVariableSourcePaths;
						ProcessAsset( const_cast<UAnimNextSharedVariables*>(SharedVariables), 0, ParentItems, SharedVariableSourcePaths);
					}
				}				
			}
			break;

		case EAnimNextSharedVariablesType::Struct:
			{				
				if (const UScriptStruct* Struct = InSharedVariablesEntry->GetStruct())
				{
					if (WeakProcessedStructs.Contains(Struct))
					{
						return true;
					}

					WeakProcessedStructs.Add(Struct);

					if (FSceneOutlinerTreeItemPtr Item = Mode->CreateItemFor<FVariablesOutlinerStructSharedVariablesItem>(Struct))
					{
						OutItems.Add(Item);
					}
					
					UE_CLOG(GOutputHierarchyDebugInformationCvar.GetValueOnAnyThread(), LogAnimation, Warning, TEXT("~ FVariablesOutlinerStructSharedVariablesItem: %s %i"), *InSharedVariablesEntry->GetObjectPath().ToString(), 0);
					
					int32 Index = 0;
					for (TFieldIterator<FProperty> It(Struct); It; ++It)
					{
						const FProperty* Property = *It;
						if (FSceneOutlinerTreeItemPtr Item = Mode->CreateItemFor<FVariablesOutlinerEntryItem>(FVariablesOutlinerEntryItem::FItemData{nullptr, Property, Index++}))
						{
							FVariablesOutlinerEntryItem* EntryItem = Item->CastTo<FVariablesOutlinerEntryItem>();
							EntryItem->WeakSharedVariablesEntry = InSharedVariablesEntry;
							OutItems.Add(Item);
						}
					}
				}
			}
			break;
		}		
		
		return true;
	});

	OutItems.Append(ParentItems);

	TSet<FString> ParsedCategories;
	for (int32 CategoryIndex = 0; CategoryIndex < EditorData->VariableAndFunctionCategories.Num(); ++CategoryIndex)
	{
		const FString& CategoryName = EditorData->VariableAndFunctionCategories[CategoryIndex];
		TArray<FString> SubCategories;
		CategoryName.ParseIntoArray(SubCategories, TEXT("|"));

		FString RebuildCategories;
		for (const FString& SubCategoryName : SubCategories)
		{
			const FString ParentCategoryName = RebuildCategories;

			if (!RebuildCategories.IsEmpty())
			{
				RebuildCategories.Append(TEXT("|"));
			}
			RebuildCategories.Append(SubCategoryName);
			
			const FString FullCategoryName = RebuildCategories;

			if (!ParsedCategories.Contains(FullCategoryName))
			{
				if (TSharedPtr<FVariablesOutlinerCategoryItem> Item = StaticCastSharedPtr<FVariablesOutlinerCategoryItem>(Mode->CreateItemFor<FVariablesOutlinerCategoryItem>(FVariablesOutlinerCategoryItem::FItemData{UncookedOnly::FUtils::GetAsset<UAnimNextRigVMAsset>(EditorData), CategoryIndex, SubCategoryName, ParentCategoryName, FullCategoryName})))
				{
					ParsedCategories.Add(FullCategoryName);
					OutItems.AddUnique(Item);

					UE_CLOG(GOutputHierarchyDebugInformationCvar.GetValueOnAnyThread(),LogAnimation, Warning, TEXT("+ FVariablesOutlinerCategoryItem: %s  %i"), *FullCategoryName, CategoryIndex);
				}
			}
		}
	}

	constexpr int32 NumberOfVariableSortValueEntriesInCategory = 1024;
	
	{
		int32 Index = 1;
		EditorData->ForEachEntryOfType<UAnimNextVariableEntry>([this, &OutItems, &Index, EditorData](UAnimNextVariableEntry* InVariable)
		{
			const int32 CategoryIndex = EditorData->VariableAndFunctionCategories.IndexOfByKey(InVariable->Category);
			if (FSceneOutlinerTreeItemPtr Item = Mode->CreateItemFor<FVariablesOutlinerEntryItem>(
				FVariablesOutlinerEntryItem::FItemData
				{
					CastChecked<UAnimNextVariableEntry>(InVariable),
					nullptr,
					(CategoryIndex != INDEX_NONE ? ((CategoryIndex + 1) * NumberOfVariableSortValueEntriesInCategory) : NumberOfVariableSortValueEntriesInCategory) + Index++
				}))
			{
				OutItems.Add(Item);
				
				UE_CLOG(GOutputHierarchyDebugInformationCvar.GetValueOnAnyThread(), LogAnimation, Warning, TEXT("\t- FVariablesOutlinerEntryItem: %s %i %s"), *InVariable->GetEntryName().ToString(), Item->CastTo<FVariablesOutlinerEntryItem>()->SortValue, InVariable->GetVariableCategory().GetData());
			}
			return true;
		});
	}
}
}
