// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsOutlinerFolderHelpers.h"

#include "DataStorage/Features.h"
#include "EditorActorFolders.h"
#include "ISceneOutlinerMode.h"
#include "ScopedTransaction.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "GameFramework/Actor.h"
#include "SSceneOutliner.h"
#include "Columns/TedsOutlinerColumns.h"
#include "TedsOutlinerItem.h"
#include "ActorFolders/ActorFolderColumns.h"
#include "ActorFolders/TedsActorFolderUtils.h"
#include "TedsActorTableNames.h"

#define LOCTEXT_NAMESPACE "TedsOutlinerFolderHelpers"

namespace UE::Editor::Outliner::Helpers
{
	namespace Private
	{
		AActor* GetActorFromTreeItem(const FSceneOutlinerTreeItemPtr& Item)
		{
			if (!Item.IsValid())
			{
				return nullptr;
			}
			if (const FTedsOutlinerTreeItem* TedsItem = Item->CastTo<FTedsOutlinerTreeItem>())
			{
				using namespace UE::Editor::DataStorage;
				if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
				{
					if (const RowHandle Row = TedsItem->GetRowHandle();
						Storage->IsDerivedFromTable(Row, ActorCompatibility::StandardActorTableName))
					{
						if (const FTypedElementUObjectColumn* Obj = Storage->GetColumn<FTypedElementUObjectColumn>(Row))
						{
							return Cast<AActor>(Obj->Object.Get());
						}
					}
				}
			}
			return nullptr;
		}

		void RegisterNewFolder(ICoreProvider& Storage, const SSceneOutliner& Outliner, RowHandle NewFolderRow)
		{
			if (!Storage.IsRowAvailable(NewFolderRow))
			{
				return;
			}

			const RowHandle OutlinerRow = Storage.LookupMappedRow(MappingDomain,FMapKey(Outliner.GetOutlinerIdentifier()));

			if (const FTedsOutlinerPendingItemActionsColumn* Column = Storage.GetColumn<FTedsOutlinerPendingItemActionsColumn>(OutlinerRow))
			{
				if (Column->OnRegisterPendingItemActions)
				{
					Column->OnRegisterPendingItemActions->Broadcast(NewFolderRow, SceneOutliner::ENewItemAction::Select | SceneOutliner::ENewItemAction::Rename);
				}
			}
		}
	}
	

	TArray<FFolder> GetFolders(ICoreProvider& Storage, const TArray<FSceneOutlinerTreeItemPtr>& Items)
	{
		TArray<FFolder> Folders;
		for (const FSceneOutlinerTreeItemPtr& Item : Items)
		{
			if (Item.IsValid())
			{
				if (const FTedsOutlinerTreeItem* TedsItem = Item->CastTo<FTedsOutlinerTreeItem>())
				{
					const RowHandle Row = TedsItem->GetRowHandle();
					if (const FFolderCompatibilityColumn* FolderColumn = Storage.GetColumn<FFolderCompatibilityColumn>(Row))
					{
						if (!FolderColumn->Folder.IsNone())
						{
							Folders.Emplace(FolderColumn->Folder);
						}
					}
				}
			}
		}
		return Folders;
	}

	FFolder CreateFolder(ICoreProvider& Storage, const SSceneOutliner& Outliner, UWorld& World, const FSceneOutlinerTreeItemPtr& ParentFolder /* = nullptr */)
	{
		FFolder Folder = FFolder::GetInvalidFolder();

		if (ParentFolder.IsValid())
		{
			if (const FTedsOutlinerTreeItem* TedsItem = ParentFolder->CastTo<FTedsOutlinerTreeItem>())
			{
				const RowHandle Row = TedsItem->GetRowHandle();
				if (const FFolderCompatibilityColumn* FolderColumn = Storage.GetColumn<FFolderCompatibilityColumn>(Row))
				{
					Folder = FolderColumn->Folder;
				}
			}
		}

		const FScopedTransaction Transaction(LOCTEXT("UndoAction_CreateFolder", "Create Folder"));

		FFolder NewFolder = FActorFolders::Get().GetDefaultFolderName(World, Folder);
		FActorFolders::Get().CreateFolder(World, NewFolder);

		Private::RegisterNewFolder(Storage, Outliner, UE::Editor::DataStorage::ActorFolders::LookupMappedRow(&Storage, NewFolder));

		return NewFolder;
	}

	FFolder CreateFolderForSelection(ICoreProvider& Storage, const SSceneOutliner& Outliner, UWorld& World, const TArray<FSceneOutlinerTreeItemPtr>& SelectedFolderItems)
	{
		TArray<FFolder> SelectedFolders = GetFolders(Storage, SelectedFolderItems);

		const FScopedTransaction Transaction(LOCTEXT("UndoAction_CreateFolder", "Create Folder"));

		const FFolder NewFolder = FActorFolders::Get().GetDefaultFolderForSelection(World, &SelectedFolders);
		FActorFolders::Get().CreateFolderContainingSelection(World, NewFolder);

		Private::RegisterNewFolder(Storage, Outliner, UE::Editor::DataStorage::ActorFolders::LookupMappedRow(&Storage, NewFolder));

		return NewFolder;
	}
}

#undef LOCTEXT_NAMESPACE
