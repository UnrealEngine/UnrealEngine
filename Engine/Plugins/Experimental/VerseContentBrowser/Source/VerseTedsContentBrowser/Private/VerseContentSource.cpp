// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseContentSource.h"

#include "VerseAssetUtils.h"
#include "VersePathKinds.h"
#include "VerseTileWidget.h"

#include "ContentBrowserDataSubsystem.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Engine/World.h"
#include "IAssetTools.h"
#include "IAssetTypeActions.h"
#include "IContentBrowserDataModule.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TedsAssetDataColumns.h"
#include "TedsVersePathRegistry.h"
#include "Templates/Tuple.h"
#include "Templates/ValueOrError.h"
#include "Textures/SlateIcon.h"
#include "Verse/VersePathRegistry.h"
#include "VerseFields/VerseFieldsAPI.h"

#define LOCTEXT_NAMESPACE "VerseContentSource"

const FName FVerseContentSource::ContentSourceName(TEXT("VerseContentSource"));

namespace VerseContentBrowser::Private
{
	/** Opens the asset editor for the Verse asset of the row, if it has one */
	static void OpenAssetEditorForRow(UE::Editor::DataStorage::RowHandle Row)
	{
		using namespace UE::Editor::DataStorage;

		const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!Storage || !Storage->IsRowAssigned(Row))
		{
			return;
		}

		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!AssetEditorSubsystem)
		{
			return;
		}

		const FAssetData AssetData = VerseContentBrowser::FindVerseAssetData(*Storage, Row);
		if (!AssetData.IsValid())
		{
			return;
		}

		// The type actions check the asset before it loads, as in the Content Browser. For an entity prefab edited in place,
		// the prefab asset definition shows a prompt to leave that edit first, and returns no asset on Cancel
		TArray<FAssetData> AssetsToOpen = { AssetData };
		if (const TSharedPtr<IAssetTypeActions> TypeActions = IAssetTools::Get().GetAssetTypeActionsForClass(AssetData.GetClass()).Pin())
		{
			AssetsToOpen = TypeActions->GetValidAssetsForPreviewOrEdit(AssetsToOpen, /*bIsPreview=*/ false);
		}
		UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem();
		const bool bFolderAllowsEdits = !ContentBrowserData
			|| ContentBrowserData->GetEditableFolderPermissionList()->PassesStartsWithFilter(AssetData.PackageName);

		// A level which opens for edit loads as an editor world, as in the Content Browser. Loaded as an inactive world, it is
		// set up once here and again when the level editor opens it. A level which does not open stays an inactive world, so
		// its thumbnail still has a set-up world. IsAssetReadOnly is the edit check of CanOpenEditorForAsset below, made on the
		// asset data before the load
		const bool bLoadAsEditorWorld = AssetData.AssetClassPath == UWorld::StaticClass()->GetClassPathName()
			&& bFolderAllowsEdits
			&& !IAssetTools::Get().IsAssetReadOnly(AssetData)
			// A world type set by another load stays, and the Remove below leaves it in place
			&& !UWorld::WorldTypePreLoadMap.Contains(AssetData.PackageName);
		if (bLoadAsEditorWorld)
		{
			UWorld::WorldTypePreLoadMap.Add(AssetData.PackageName, EWorldType::Editor);
		}
		UObject* Asset = AssetsToOpen.IsEmpty() ? nullptr : AssetsToOpen[0].GetAsset();
		if (bLoadAsEditorWorld)
		{
			UWorld::WorldTypePreLoadMap.Remove(AssetData.PackageName);
		}
		if (!Asset)
		{
			return;
		}

		// An asset which cannot be edited, such as a cooked asset or an asset in a folder which does not allow edits, opens
		// read-only, as in the Content Browser
		if (bFolderAllowsEdits && AssetEditorSubsystem->CanOpenEditorForAsset(Asset, EAssetTypeActivationOpenedMethod::Edit, /*OutErrorMsg=*/ nullptr))
		{
			AssetEditorSubsystem->OpenEditorForAsset(Asset);
		}
		else if (AssetEditorSubsystem->CanOpenEditorForAsset(Asset, EAssetTypeActivationOpenedMethod::View, /*OutErrorMsg=*/ nullptr))
		{
			AssetEditorSubsystem->OpenEditorForAsset(
				Asset,
				EToolkitMode::Standalone,
				/*OpenedFromLevelEditor=*/ nullptr,
				/*bShowProgressWindow=*/ true,
				EAssetTypeActivationOpenedMethod::View);
		}
	}
} // namespace VerseContentBrowser::Private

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
	VerseContentBrowser::Private::OpenAssetEditorForRow(Row);
	return true;
}

#undef LOCTEXT_NAMESPACE
