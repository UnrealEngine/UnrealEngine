// Copyright Epic Games, Inc. All Rights Reserved.

#include "VariablesOutlinerHierarchy.h"

#include "AnimNextRigVMAsset.h"
#include "ISceneOutlinerMode.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "VariablesOutlinerAssetItem.h"
#include "VariablesOutlinerDataInterfaceItem.h"
#include "VariablesOutlinerMode.h"
#include "WorkspaceAssetRegistryInfo.h"
#include "VariablesOutlinerEntryItem.h"
#include "Entries/AnimNextSharedVariablesEntry.h"
#include "Entries/AnimNextRigVMAssetEntry.h"
#include "Entries/AnimNextVariableEntry.h"
#include "Variables/SVariablesView.h"
#include "Variables/AnimNextSharedVariables.h"

namespace UE::AnimNext::Editor
{

FVariablesOutlinerHierarchy::FVariablesOutlinerHierarchy(ISceneOutlinerMode* Mode)
	: ISceneOutlinerHierarchy(Mode)
{
}

void FVariablesOutlinerHierarchy::CreateItems(TArray<FSceneOutlinerTreeItemPtr>& OutItems) const
{
	SVariablesOutliner* Outliner = static_cast<FVariablesOutlinerMode* const>(Mode)->GetOutliner();
	for(const TSoftObjectPtr<UAnimNextRigVMAsset>& SoftAsset : Outliner->Assets)
	{
		UAnimNextRigVMAsset* Asset = SoftAsset.Get();
		if(Asset == nullptr)
		{
			continue;
		}

		const UAnimNextRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(Asset);
		if (EditorData == nullptr)
		{
			continue;
		}

		if (FSceneOutlinerTreeItemPtr Item = Mode->CreateItemFor<FVariablesOutlinerAssetItem>(SoftAsset))
		{
			OutItems.Add(Item);
		}

		EditorData->ForEachEntryOfType<UAnimNextVariableEntry>([this, &OutItems](UAnimNextVariableEntry* InVariable)
		{
			if (FSceneOutlinerTreeItemPtr Item = Mode->CreateItemFor<FVariablesOutlinerEntryItem>(CastChecked<UAnimNextVariableEntry>(InVariable)))
			{
				OutItems.Add(Item);
			}
			return true;
		});

		EditorData->ForEachEntryOfType<UAnimNextSharedVariablesEntry>([this, &OutItems](UAnimNextSharedVariablesEntry* InInterfaceEntry)
		{
			if (FSceneOutlinerTreeItemPtr Item = Mode->CreateItemFor<FVariablesOutlinerDataInterfaceItem>(CastChecked<UAnimNextSharedVariablesEntry>(InInterfaceEntry)))
			{
				OutItems.Add(Item);
			}

			auto AddDataInterface = [this, &OutItems](UAnimNextSharedVariablesEntry* InDataInterfaceEntry, UAnimNextSharedVariablesEntry* InRootDataInterfaceEntry, auto& InAddDataInterface) -> void
			{
				switch (InDataInterfaceEntry->GetType())
				{
				case EAnimNextSharedVariablesType::Asset:
					{
						UAnimNextRigVMAssetEditorData* InterfaceEditorData = UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(InDataInterfaceEntry->GetAsset());
						InterfaceEditorData->ForEachEntryOfType<UAnimNextVariableEntry>([this, &OutItems, InRootDataInterfaceEntry](UAnimNextVariableEntry* InVariable)
						{
							if(InVariable->GetExportAccessSpecifier() == EAnimNextExportAccessSpecifier::Public)
							{
								if (FSceneOutlinerTreeItemPtr Item = Mode->CreateItemFor<FVariablesOutlinerEntryItem>(CastChecked<UAnimNextVariableEntry>(InVariable)))
								{
									FVariablesOutlinerEntryItem* EntryItem = Item->CastTo<FVariablesOutlinerEntryItem>();
									EntryItem->WeakDataInterfaceEntry = InRootDataInterfaceEntry;
									OutItems.Add(Item);
								}
							}
							return true;
						});

						InterfaceEditorData->ForEachEntryOfType<UAnimNextSharedVariablesEntry>([this, &OutItems, &InAddDataInterface, InRootDataInterfaceEntry](UAnimNextSharedVariablesEntry* InSubInterfaceEntry)
						{
							InAddDataInterface(InSubInterfaceEntry, InRootDataInterfaceEntry, InAddDataInterface);
							return true;
						});
						break;
					}
				case EAnimNextSharedVariablesType::Struct:
					{
						const UScriptStruct* Struct = InDataInterfaceEntry->GetStruct();
						for (TFieldIterator<FProperty> It(Struct); It; ++It)
						{
							const FProperty* Property = *It;
							if (FSceneOutlinerTreeItemPtr Item = Mode->CreateItemFor<FVariablesOutlinerEntryItem>(Property))
							{
								FVariablesOutlinerEntryItem* EntryItem = Item->CastTo<FVariablesOutlinerEntryItem>();
								EntryItem->WeakDataInterfaceEntry = InRootDataInterfaceEntry;
								OutItems.Add(Item);
							}
						}
						break;
					}
				}
			};

			AddDataInterface(InInterfaceEntry, InInterfaceEntry, AddDataInterface);

			return true;
		});
	}
}

FSceneOutlinerTreeItemPtr FVariablesOutlinerHierarchy::FindOrCreateParentItem(const ISceneOutlinerTreeItem& Item, const TMap<FSceneOutlinerTreeItemID, FSceneOutlinerTreeItemPtr>& Items, bool bCreate)
{
	if (const FVariablesOutlinerEntryItem* EntryItem = Item.CastTo<FVariablesOutlinerEntryItem>())
	{
		UAnimNextSharedVariablesEntry* SharedVariablesEntry = EntryItem->WeakDataInterfaceEntry.Get();
		if(SharedVariablesEntry != nullptr)
		{
			// Add as part of an imported data interface, so use that as parent
			TSoftObjectPtr<UAnimNextRigVMAssetEntry> SoftObjectPtr(SharedVariablesEntry); 
			uint32 Hash = GetTypeHash(SoftObjectPtr);

			if (const FSceneOutlinerTreeItemPtr* ParentItem = Items.Find(Hash))
			{
				return *ParentItem;
			}
		}
		else
		{
			UAnimNextRigVMAssetEntry* Entry = EntryItem->WeakEntry.Get();
			if (Entry == nullptr)
			{
				return nullptr;
			}

			UAnimNextRigVMAsset* Asset = Entry->GetTypedOuter<UAnimNextRigVMAsset>();
			if (Entry == nullptr)
			{
				return nullptr;
			}

			TSoftObjectPtr<UAnimNextRigVMAsset> SoftObjectPtr(Asset);
			uint32 Hash = GetTypeHash(SoftObjectPtr);

			if (const FSceneOutlinerTreeItemPtr* ParentItem = Items.Find(Hash))
			{
				return *ParentItem;
			}
		}
	}

	if (const FVariablesOutlinerDataInterfaceItem* InterfaceItem = Item.CastTo<FVariablesOutlinerDataInterfaceItem>())
	{
		UAnimNextRigVMAssetEntry* Entry = InterfaceItem->WeakEntry.Get();
		if (Entry == nullptr)
		{
			return nullptr;
		}

		UAnimNextRigVMAsset* Asset = Entry->GetTypedOuter<UAnimNextRigVMAsset>();
		if (Entry == nullptr)
		{
			return nullptr;
		}

		TSoftObjectPtr<UAnimNextRigVMAsset> SoftObjectPtr(Asset);
		uint32 Hash = GetTypeHash(SoftObjectPtr);

		if (const FSceneOutlinerTreeItemPtr* ParentItem = Items.Find(Hash))
		{
			return *ParentItem;
		}
	}

	return nullptr;
}

}
