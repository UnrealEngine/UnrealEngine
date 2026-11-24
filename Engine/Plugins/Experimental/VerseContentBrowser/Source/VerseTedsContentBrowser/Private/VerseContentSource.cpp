// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseContentSource.h"

#include "VerseAssetUtils.h"
#include "VersePathKinds.h"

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
#include "Subsystems/AssetEditorSubsystem.h"
#include "TedsVersePathRegistry.h"
#include "Templates/Tuple.h"
#include "Templates/ValueOrError.h"
#include "Textures/SlateIcon.h"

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

void FVerseContentSource::GetAssetViewInitParams(UE::Editor::ContentBrowser::FTableViewerInitParams& OutInitParams)
{
	using namespace UE::Editor::DataStorage;

	OutInitParams.CellWidgetPurpose = IUiProvider::FPurposeInfo("ContentBrowser", "TileLabel", NAME_None).GeneratePurposeID();
	OutInitParams.TableViewMode = ETableViewMode::Type::Tile;

	OutInitParams.QueryDescription = Queries::Select()
		.Where(VerseContentBrowser::MakeFolderConditions() || VerseContentBrowser::MakeAssetConditions())
		.Compile();

	OutInitParams.OnItemDoubleClicked = &VerseContentBrowser::Private::OpenAssetEditorForRow;

	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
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

		OutInitParams.GetItemLabel = [Storage](RowHandle Row) -> FText
		{
			// No label for the root row "/"
			if (GetVersePathKind(*Storage, Row).GetValueOr(EVersePathKind::Undetermined) == EVersePathKind::Root)
			{
				return FText::GetEmpty();
			}
			const TValueOrError<FName, UE::UnifiedError::FError> Name = GetVersePathName(*Storage, Row);
			return Name.HasValue() ? FText::FromName(Name.GetValue()) : FText::GetEmpty();
		};

		// The table viewer hides each field with no Verse asset, such as a color of /Verse.org/Colors/NamedColors written in
		// Verse code
		OutInitParams.ShouldShowItem = [Storage](RowHandle Row)
		{
			return GetVersePathKind(*Storage, Row).GetValueOr(EVersePathKind::Undetermined) != EVersePathKind::Field
				|| Storage->IsRowAvailable(VerseContentBrowser::FindFieldAssetRow(*Storage, Row));
		};
	}
}

#undef LOCTEXT_NAMESPACE
