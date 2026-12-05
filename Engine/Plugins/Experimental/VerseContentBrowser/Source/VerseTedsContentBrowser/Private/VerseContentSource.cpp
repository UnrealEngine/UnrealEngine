// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseContentSource.h"

#include "VerseAssetUtils.h"
#include "VerseContextMenu.h"
#include "VersePathKinds.h"
#include "VerseTileWidget.h"

#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "TedsAssetDataColumns.h"
#include "TedsVersePathRegistry.h"
#include "Templates/Tuple.h"
#include "Templates/ValueOrError.h"
#include "Textures/SlateIcon.h"
#include "Verse/VersePathRegistry.h"
#include "VerseFields/VerseFieldsAPI.h"

#define LOCTEXT_NAMESPACE "VerseContentSource"

const FName FVerseContentSource::ContentSourceName(TEXT("VerseContentSource"));

FName FVerseContentSource::GetName()
{
	return ContentSourceName;
}

FText FVerseContentSource::GetDisplayName()
{
	return LOCTEXT("VerseContentSourceDisplayName", "Verse");
}

FSlateIcon FVerseContentSource::GetIcon()
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), "ContentBrowser.TabIcon");
}

FVerseContentSource::FVerseContentSource()
	: Storage(UE::Editor::DataStorage::GetMutableDataStorageFeature<UE::Editor::DataStorage::ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName))
{
}

FVerseContentSource::~FVerseContentSource()
{
	StopObservingItems();
}

void FVerseContentSource::OnContentSourceEnabled()
{
	StartObservingItems();
}

void FVerseContentSource::OnContentSourceDisabled()
{
	StopObservingItems();
}

void FVerseContentSource::StartObservingItems()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (VersePathRegistryUpdatedHandle.IsValid())
	{
		return;
	}
	// A Verse compile changes the Verse rows: their names and their kinds
	VersePathRegistryUpdatedHandle = UE::VersePathRegistry::FVersePathRegistry::Get().OnRegistryUpdated().AddLambda(
		[this](const UE::VersePathRegistry::FRegistryEvents&)
		{
			RequestItemsChangedBroadcastForAllItems();
		});
	// A rename of an asset, such as of an entity prefab, renames the Verse class of the asset in place, with no update of the Verse
	// path registry. The views read the name of a row and no other column of the asset yet, so this is the only asset observer
	if (Storage)
	{
		AssetObservers.Add(Storage->RegisterQuery(
			Select(
				TEXT("VerseContentBrowser: Update the views on a rename of an asset"),
				FObserver::OnAdd<FUpdatedPathTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle Row)
				{
					RequestItemsChangedBroadcastForAsset(Row);
				})
			.Where()
				.All<FAssetDataColumn_Experimental>()
			.Compile()));
	}
}

void FVerseContentSource::StopObservingItems()
{
	using namespace UE::Editor::DataStorage;

	UE::VersePathRegistry::FVersePathRegistry::Get().OnRegistryUpdated().Remove(VersePathRegistryUpdatedHandle);
	VersePathRegistryUpdatedHandle.Reset();
	// The data storage can shut down before the content source
	if (Storage && GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName) == Storage)
	{
		for (const QueryHandle Observer : AssetObservers)
		{
			Storage->UnregisterQuery(Observer);
		}
	}
	AssetObservers.Reset();
	if (ItemsChangedTicker.IsValid())
	{
		FTSTicker::RemoveTicker(ItemsChangedTicker);
		ItemsChangedTicker.Reset();
	}
	ChangedAssetRows.Reset();
	ChangedItems.Reset();
	bAreAllItemsChanged = false;
}

void FVerseContentSource::RequestItemsChangedBroadcastForAllItems()
{
	bAreAllItemsChanged = true;
	ChangedItems.Reset();
	StartItemsChangedTicker();
}

void FVerseContentSource::AddChangedItem(UE::Editor::DataStorage::RowHandle VerseRow)
{
	if (!bAreAllItemsChanged)
	{
		ChangedItems.Add(VerseRow);
	}
}

void FVerseContentSource::AddChangedAssetLink(UE::Editor::DataStorage::RowHandle LinkRow)
{
	using namespace UE::Editor::DataStorage;

	if (!Storage || !Storage->IsRowAvailable(LinkRow))
	{
		return;
	}
	// The value row of a field shows its asset in the Verse row of the field
	const RelationTypeHandle FieldValueOfRelation = UE::EntityEditor::VerseFields::FindFieldValueOfRelationType(*Storage);
	const RowHandle FieldRow = Storage->IsValidRelationType(FieldValueOfRelation)
		? Storage->GetRelationObject(FieldValueOfRelation, LinkRow)
		: InvalidRowHandle;
	if (Storage->IsRowAvailable(FieldRow))
	{
		AddChangedItem(FieldRow);
		return;
	}
	// The type info row of a class shows its asset in the Verse row of the class
	const FTypedElementClassTypeInfoColumn* TypeInfo = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(LinkRow);
	const UClass* Class = TypeInfo ? TypeInfo->TypeInfo.Get() : nullptr;
	const RowHandle ClassRow = Class ? UE::Editor::DataStorage::ResolveClassVersePathRow(*Storage, *Class).GetValueOr(FTedsRowHandle{}) : InvalidRowHandle;
	// A class with no Verse row yet has no row in a view to update
	if (!Storage->IsRowAvailable(ClassRow))
	{
		return;
	}
	if (VerseContentBrowser::IsShownVersePathRow(*Storage, ClassRow))
	{
		AddChangedItem(ClassRow);
	}
	else
	{
		// A hidden base class, such as SM_Chair_reflected, gives its asset to the shown classes below it
		bAreAllItemsChanged = true;
		ChangedItems.Reset();
	}
}

void FVerseContentSource::RequestItemsChangedBroadcastForAsset(UE::Editor::DataStorage::RowHandle AssetRow)
{
	ChangedAssetRows.Add(AssetRow);
	StartItemsChangedTicker();
}

void FVerseContentSource::StartItemsChangedTicker()
{
	using namespace UE::Editor::DataStorage;

	if (ItemsChangedTicker.IsValid())
	{
		return;
	}
	ItemsChangedTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
	{
		ItemsChangedTicker.Reset();
		// The observers of the asset rows run inside the update of the data storage, so the relations are read on the tick after it.
		// A rename of an asset with no Verse row, such as an engine asset, changes no view
		const RelationTypeHandle VerseTypeAssetRelation = Storage
			? Storage->FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName)
			: InvalidRelationTypeHandle;
		if (Storage && Storage->IsValidRelationType(VerseTypeAssetRelation))
		{
			// The rows with the link to an asset are value rows and type info rows, not the Verse rows of the views
			TArray<RowHandle> LinkRows;
			for (const RowHandle AssetRow : ChangedAssetRows)
			{
				if (Storage->IsRowAvailable(AssetRow))
				{
					LinkRows.Reset();
					Storage->GetRelationSubjects(VerseTypeAssetRelation, AssetRow, LinkRows);
					for (const RowHandle LinkRow : LinkRows)
					{
						AddChangedAssetLink(LinkRow);
					}
				}
			}
		}
		ChangedAssetRows.Reset();
		if (bAreAllItemsChanged || !ChangedItems.IsEmpty())
		{
			// An empty array tells the views that any row can have changed
			const TArray<RowHandle> BroadcastItems = bAreAllItemsChanged ? TArray<RowHandle>() : ChangedItems.Array();
			ChangedItems.Reset();
			bAreAllItemsChanged = false;
			OnItemsChanged().Broadcast(BroadcastItems);
		}
		return false;
	}));
}

void FVerseContentSource::GetAssetViewInitParams(UE::Editor::ContentBrowser::FTableViewerInitParams& OutInitParams)
{
	using namespace UE::Editor::DataStorage;

	OutInitParams.CellWidgetPurpose = UVerseTileWidgetFactory::GetCellPurpose();
	OutInitParams.InitialViewMode = EAssetViewType::Tile;
	OutInitParams.bShowViewSettings = true;
	// The Name, Type and Path columns of SAssetView. The List view hides the path. No row has the dummy tags: each gives its column a
	// TEDS column type, which selects its cell constructor
	OutInitParams.ColumnParams = {
		{ .Type = FVerseNameColumnDummyTag::StaticStruct(), .bCanBeHidden = false },
		{ FVerseTypeColumnDummyTag::StaticStruct() },
		{ .Type = FVersePathColumnDummyTag::StaticStruct(), .bHiddenInListView = true } };

	OutInitParams.QueryDescription = Queries::Select()
		.Where(VerseContentBrowser::MakeFolderConditions() || VerseContentBrowser::MakeAssetConditions())
		.Compile();

	if (Storage)
	{
		if (const TValueOrError<RelationTypeHandle, UE::UnifiedError::FError> ParentRelation = GetVersePathParentRelation(*Storage);
			ParentRelation.HasValue())
		{
			OutInitParams.Hierarchy.Emplace();
			OutInitParams.Hierarchy->NavigationHierarchy = ParentRelation.GetValue();
			OutInitParams.Hierarchy->NavigableConditions = VerseContentBrowser::MakeFolderConditions();
			Tie(OutInitParams.Hierarchy->RootLocationDomain, OutInitParams.Hierarchy->RootLocationKey) = GetVersePathRootMapping();
			OutInitParams.Hierarchy->TreeTitle = LOCTEXT("DomainsHeader", "Domains");
			OutInitParams.Hierarchy->FolderColor = FStyleColors::AccentBlue;
		}

		// Hides the functions, the aliases, the fields with no Verse asset and the generated bases of the classes of assets
		OutInitParams.ExcludedItems = [Storage = Storage](RowHandle Row)
		{
			return !VerseContentBrowser::IsShownVersePathRow(*Storage, Row);
		};
	}
}

bool FVerseContentSource::OnItemDoubleClicked(UE::Editor::DataStorage::RowHandle Row)
{
	VerseContentBrowser::OpenAssetEditorForRows({ Row });
	return true;
}

bool FVerseContentSource::FillItemContextMenu(FMenuBuilder& MenuBuilder, TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows)
{
	// Looked up again, as the data storage can shut down before the content source
	UE::Editor::DataStorage::ICoreProvider* CurrentStorage =
		UE::Editor::DataStorage::GetMutableDataStorageFeature<UE::Editor::DataStorage::ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);
	return CurrentStorage && VerseContentBrowser::FillContextMenu(MenuBuilder, *CurrentStorage, SelectedRows);
}

#undef LOCTEXT_NAMESPACE
