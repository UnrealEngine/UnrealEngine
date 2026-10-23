// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaDataViewer/EntityMetaDataTreeModel.h"

namespace UE::EntityMetaData::Editor
{
	void FEntityMetaDataTreeModel::Rebuild(const FEntityMetaDataStore& Store)
	{
		Roots.Reset();
		ItemsByPath.Reset();
		ItemsByPath.Reserve(Store.Num());

		Store.ForEachRoot([this, &Store](FEntityMetaDataId Root)
		{
			Roots.Add(AddItem(Store, Root, nullptr));
		});

		ApplyFilter();
	}

	void FEntityMetaDataTreeModel::Reset()
	{
		Roots.Reset();
		FilteredRoots.Reset();
		ItemsByPath.Reset();
		NumFilteredItems = 0;
	}

	void FEntityMetaDataTreeModel::SetFilterText(const FString& InFilterText)
	{
		FilterText = InFilterText;
		ApplyFilter();
	}

	TSharedPtr<FEntityMetaDataTreeItem> FEntityMetaDataTreeModel::FindItem(const FSoftObjectPath& Path) const
	{
		const TSharedPtr<FEntityMetaDataTreeItem>* Found = ItemsByPath.Find(Path);
		return Found ? *Found : nullptr;
	}

	TSharedPtr<FEntityMetaDataTreeItem> FEntityMetaDataTreeModel::AddItem(const FEntityMetaDataStore& Store, FEntityMetaDataId Id,
		const TSharedPtr<FEntityMetaDataTreeItem>& Parent)
	{
		const FEntityRecord& Record = Store.GetRecord(Id);
		TSharedPtr<FEntityMetaDataTreeItem> Item = MakeShared<FEntityMetaDataTreeItem>();
		Item->Path = Record.Path;
		Item->Name = Record.Name;
		Item->ClassPath = Store.GetClassPath(Id);
		Item->PackageName = Store.GetPackageName(Id);
		Item->NumMetadataStructs = Record.Metadata.Num();
		Item->bExternalPackage = Record.bExternalPackage;
		Item->bHasExternalChildren = Record.bHasExternalChildren;
		Item->bGatheredLive = Store.WasPackageGatheredLive(Item->PackageName);
		Item->Parent = Parent;
		ItemsByPath.Add(Item->Path, Item);

		Store.ForEachChild(Id, [this, &Store, &Item](FEntityMetaDataId Child)
		{
			Item->Children.Add(AddItem(Store, Child, Item));
		});
		return Item;
	}

	void FEntityMetaDataTreeModel::ApplyFilter()
	{
		FilteredRoots.Reset();
		NumFilteredItems = 0;
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Root : Roots)
		{
			if (FilterItem(*Root))
			{
				FilteredRoots.Add(Root);
			}
		}
	}

	bool FEntityMetaDataTreeModel::FilterItem(FEntityMetaDataTreeItem& Item)
	{
		Item.FilteredChildren.Reset();
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Child : Item.Children)
		{
			if (FilterItem(*Child))
			{
				Item.FilteredChildren.Add(Child);
			}
		}

		const bool bPasses = FilterText.IsEmpty()
			|| !Item.FilteredChildren.IsEmpty()
			|| Item.Path.ToString().Contains(FilterText)
			|| Item.ClassPath.ToString().Contains(FilterText);
		Item.bPassesFilter = bPasses;
		if (bPasses)
		{
			++NumFilteredItems;
		}
		return bPasses;
	}
}
