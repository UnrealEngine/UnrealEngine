// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsOutlinerFolderHelpers.h"

#include "DataStorage/Features.h"
#include "Editor.h"
#include "EditorActorFolders.h"
#include "ISceneOutlinerMode.h"
#include "ScopedTransaction.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "GameFramework/Actor.h"
#include "SSceneOutliner.h"
#include "Selection.h"
#include "Columns/TedsOutlinerColumns.h"
#include "TedsOutlinerHelpers.h"
#include "TedsOutlinerItem.h"
#include "ActorFolders/ActorFolderColumns.h"
#include "ActorFolders/TedsActorFolderUtils.h"
#include "Factories/TedsEditorHierarchyFactory.h"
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
						Storage->IsInTable(Row, ActorCompatibility::StandardActorTableName))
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

		// Walks the descendants of Root in the editor object hierarchy and invokes a specifiedFunction for each row
		void ForEachDescendant(SSceneOutliner& Outliner, const FSceneOutlinerTreeItemPtr& Root, bool bCollectImmediateChildrenOnly, 
			bool bKeepRootSelected, TFunctionRef<void(const ICoreProvider& Storage, RowHandle Row)> Function)
		{
			using namespace UE::Editor::DataStorage;

			if (!Root.IsValid())
			{
				return;
			}
			const FTedsOutlinerTreeItem* TedsRoot = Root->CastTo<FTedsOutlinerTreeItem>();
			if (!TedsRoot)
			{
				return;
			}
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!Storage)
			{
				return;
			}

			const FHierarchyHandle Hierarchy = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
			if (!Storage->IsValidHierarchyHandle(Hierarchy))
			{
				return;
			}

			const TSharedRef<ISceneOutliner> OutlinerRef = StaticCastSharedRef<ISceneOutliner>(Outliner.AsShared());
			Outliner.SetItemExpansion(Root, true);

			auto Visit = [OutlinerRef, &Function, bExpand = !bCollectImmediateChildrenOnly](const ICoreProvider& Storage, RowHandle Row)
			{
				Function(Storage, Row);

				// Only expand non-immediate descendants because the root was already expanded for them.
				if (bExpand)
				{
					if (FSceneOutlinerTreeItemPtr Item = Helpers::GetTreeItemFromRowHandle(&Storage, OutlinerRef, Row))
					{
						OutlinerRef->SetItemExpansion(Item, true);
					}
				}
			};

			const RowHandle RootRow = TedsRoot->GetRowHandle();
			if (bCollectImmediateChildrenOnly)
			{
				if (bKeepRootSelected)
				{
					Visit(*Storage, RootRow);
				}
				Storage->IterateChildren(Hierarchy, RootRow,
					[&Visit](const ICoreProvider& Storage, RowHandle Child) -> bool
					{
						Visit(Storage, Child);
						return true;
					});
			}
			else
			{
				Storage->WalkDepthFirst(Hierarchy, RootRow,
					[RootRow, bKeepRootSelected, &Visit](const ICoreProvider& Storage, RowHandle, RowHandle Target)
					{
						if (bKeepRootSelected || Target != RootRow)
						{
							Visit(Storage, Target);
						}
					});
			}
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

	void SelectDescendants(ICoreProvider& Storage, SSceneOutliner& Outliner, const TArray<FSceneOutlinerTreeItemPtr>& Roots, 
		bool bSelectImmediateChildrenOnly, bool bKeepRootSelected)
	{
		if (!GEditor)
		{
			return;
		}

		TArray<AActor*> ActorsToSelect;
		TArray<FFolder> FoldersToSelect;
		
		for (const FSceneOutlinerTreeItemPtr& Root : Roots)
		{
			Private::ForEachDescendant(Outliner, Root, bSelectImmediateChildrenOnly, bKeepRootSelected,
				[&ActorsToSelect, &FoldersToSelect](const ICoreProvider& Storage, RowHandle Row)
			{
				if (Storage.IsInTable(Row, ActorCompatibility::StandardActorTableName))
				{
					if (const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(Row))
					{
						if (AActor* Actor = Cast<AActor>(ObjectColumn->Object.Get()))
						{
							ActorsToSelect.Add(Actor);
						}
					}
				}
				else if (Storage.IsInTable(Row, UE::Editor::DataStorage::ActorFolders::GetActorFolderTableName()))
				{
					if (const FFolderCompatibilityColumn* FolderColumn = Storage.GetColumn<FFolderCompatibilityColumn>(Row))
					{
						if (!FolderColumn->Folder.IsNone())
						{
							FoldersToSelect.Add(FolderColumn->Folder);
						}
					}
				}
			});
		}
		if (ActorsToSelect.IsEmpty() && FoldersToSelect.IsEmpty())
		{
			return;
		}

		GEditor->SelectNone(/*bNoteSelectionChange*/ false, /*bDeselectBSPSurfs*/ true);
		USelection* Selection = GEditor->GetSelectedActors();
		Selection->BeginBatchSelectOperation();
		for (AActor* Actor : ActorsToSelect)
		{
			GEditor->SelectActor(Actor, /*bInSelected*/ true, /*bNotify*/ false);
		}
		for (const FFolder& Folder : FoldersToSelect)
		{
			UE::Editor::DataStorage::ActorFolders::SelectFolder(&Storage, Folder);
		}
		Selection->EndBatchSelectOperation(/*bNotify*/ false);
		GEditor->NoteSelectionChange();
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
