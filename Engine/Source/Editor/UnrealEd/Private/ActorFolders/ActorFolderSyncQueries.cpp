// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActorFolderSyncQueries.h"

#include "ActorFolders/ActorFolderColumns.h"
#include "ActorFolderFactory.h"
#include "EditorActorFolders.h"
#include "EditorFolderUtils.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Level.h"

void UTedsActorFolderSyncFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	const IConsoleVariable* TedsFoldersCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.Folders"));

	if (TedsFoldersCvar  && TedsFoldersCvar->GetBool())
	{
		RegisterLabelQueries(InDataStorage);
		RegisterTypeInfoQueries(InDataStorage);
		RegisterMiscQueries(InDataStorage);
	}
}


void UTedsActorFolderSyncFactory::RegisterLabelQueries(UE::Editor::DataStorage::ICoreProvider& InDataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;

	// We have to defer the rename because for legacy FFolders it deletes and re-creates the folder which re-registers them in TEDS. 
	// Which cannot be done while we are in a query callback.

	struct FRenameFolderCommand
	{
		void operator()() const
		{
			FEditorFolderUtils::RenameFolder(Folder,
				FText::FromString(NewLabel), World.Get());
			
		}
		FFolder Folder;
		FString NewLabel;
		TWeakObjectPtr<UWorld> World;
	};
	
	InDataStorage.RegisterQuery(
		Select(
			TEXT("Sync folder name to label column"),
			FProcessor(EQueryTickPhase::PrePhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
				.SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementLabelColumn& LabelColumn,
				const FTypedElementLabelHashColumn& LabelHashColumn, const FFolderCompatibilityColumn& FolderColumn,
				const FTypedElementWorldColumn& WorldColumn)
			{
				FString FolderLabel = FolderColumn.Folder.GetLeafName().ToString();
				uint64 FolderLabelHash = CityHash64(reinterpret_cast<const char*>(*FolderLabel), FolderLabel.Len() * sizeof(**FolderLabel));

				if (LabelHashColumn.LabelHash != FolderLabelHash)
				{
					FRenameFolderCommand Command{.Folder = FolderColumn.Folder, .NewLabel = LabelColumn.Label, .World = WorldColumn.World};
					Context.PushCommand(Command);
				}
			}
		)
		.Where(TColumn<FFolderTag>() && TColumn<FTypedElementSyncBackToWorldTag>())
		.Compile()
	);

	InDataStorage.RegisterQuery(
		Select(
			TEXT("Sync label column to folder name"),
			FProcessor(EQueryTickPhase::PostPhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FFolderCompatibilityColumn& FolderColumn,
				FTypedElementLabelColumn& LabelColumn, FTypedElementLabelHashColumn& LabelHashColumn)
			{
				FString FolderLabel = FolderColumn.Folder.GetLeafName().ToString();
				uint64 FolderLabelHash = CityHash64(reinterpret_cast<const char*>(*FolderLabel), FolderLabel.Len() * sizeof(**FolderLabel));

				if (LabelHashColumn.LabelHash != FolderLabelHash)
				{
					LabelColumn.Label = FolderLabel;
					LabelHashColumn.LabelHash = FolderLabelHash;
				}
			}
		)
		.Where(TColumn<FFolderTag>() && TColumn<FTypedElementSyncFromWorldTag>())
		.Compile()
		);
}

void UTedsActorFolderSyncFactory::RegisterTypeInfoQueries(UE::Editor::DataStorage::ICoreProvider& InDataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;

	const FText FolderTypeName = NSLOCTEXT("TedsActorFolderSyncFactory", "FolderTypeName", "Folder");
	
	InDataStorage.RegisterQuery(
		Select(
			TEXT("Sync folder type name to type info display override column"),
			FProcessor(EQueryTickPhase::PrePhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[this, FolderTypeName](IQueryContext& Context, RowHandle RowHandle)
			{
				Context.AddColumn(RowHandle, FTypedElementTypeInfoDisplayOverrideColumn{ .TypeDisplayName = FolderTypeName });
			}
		)
		.Where()
			.All<FFolderCompatibilityColumn, FTypedElementSyncFromWorldTag>()
			.None<FTypedElementTypeInfoDisplayOverrideColumn>()
		.Compile()
	);
}

void UTedsActorFolderSyncFactory::RegisterMiscQueries(UE::Editor::DataStorage::ICoreProvider& InDataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;

	// For actor folders, the FFolder data can change without the row getting unregistered and re-registered in TEDS (unlike legacy FFolders)
	// This query makes sure the FFolder in TEDS has the correct data
	InDataStorage.RegisterQuery(
		Select(
			TEXT("Sync FFolder from ActorFolder"),
			FProcessor(EQueryTickPhase::PrePhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[this](RowHandle RowHandle, const FTypedElementUObjectColumn& ObjectColumn, FFolderCompatibilityColumn& FolderColumn)
			{
				if (UActorFolder* ActorFolder = Cast<UActorFolder>(ObjectColumn.Object.Get(true)))
				{
					FolderColumn.Folder = ActorFolder->GetFolder();
				}
			}
		)
		.Where(TColumn<FFolderTag>() && TColumn<FTypedElementSyncFromWorldTag>())
		.Compile()
	);
	
	InDataStorage.RegisterQuery(
		Select(
			TEXT("Add level column to folder row"),
			FProcessor(EQueryTickPhase::DuringPhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle RowHandle, FRootObjectColumn& RootObjectColumn)
			{
				UObject* RootObj = FFolder::GetRootObjectPtr(RootObjectColumn.RootObject);
					
				if (ULevel* OwningLevel = Cast<ULevel>(RootObj))
				{
					Context.AddColumn(RowHandle, FTypedElementLevelColumn{.Level = OwningLevel});
				}
				else
				{
					Context.RemoveColumns<FTypedElementLevelColumn>(RowHandle);
				}
			}
		)
		.Where(TColumn<FFolderTag>() && TColumn<FTypedElementSyncFromWorldTag>())
		.Compile()
	);

	InDataStorage.RegisterQuery(
		Select(
			TEXT("Sync FFolder root object to FRootObjectColumn"),
			FProcessor(EQueryTickPhase::PrePhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext&, RowHandle, const FFolderCompatibilityColumn& FolderColumn, FRootObjectColumn& RootObjectColumn)
			{
				RootObjectColumn.RootObject = FolderColumn.Folder.GetRootObject();
			}
		)
		.Where(TColumn<FFolderTag>() && TColumn<FTypedElementSyncFromWorldTag>())
		.Compile()
	);
}