// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsContentBrowserAssetViewWidget.h"

#include "SNavigableContentView.h"
#include "ContentSources/IContentSource.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "Widgets/SNullWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsContentBrowserAssetViewWidget)

#define LOCTEXT_NAMESPACE "ContentBrowserAssetViewWidget"

namespace TedsContentBrowser::Private
{
	static const UE::Editor::DataStorage::IUiProvider::FPurposeID
		Purpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo("ContentBrowser", "AssetView", NAME_None).GeneratePurposeID());
}

void UContentBrowserAssetViewWidgetFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	DataStorageUi.RegisterWidgetPurpose(
		UE::Editor::DataStorage::IUiProvider::FPurposeInfo("ContentBrowser", "AssetView", NAME_None,
			UE::Editor::DataStorage::IUiProvider::EPurposeType::UniqueByName,
			LOCTEXT("ContentBrowserAssetView_PurposeDescription", "Widget that displays a table viewer in the content browser")));
}

void UContentBrowserAssetViewWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FContentBrowserAssetViewWidgetConstructor>(DataStorageUi.FindPurpose(TedsContentBrowser::Private::Purpose));
}

FContentBrowserAssetViewWidgetConstructor::FContentBrowserAssetViewWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FContentBrowserAssetViewWidgetConstructor::FContentBrowserAssetViewWidgetConstructor(const UScriptStruct* TypeInfo)
	: FSimpleWidgetConstructor(TypeInfo)
{
}

TSharedPtr<SWidget> FContentBrowserAssetViewWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage::Queries;

	if (FContentSourceColumn* ContentSourceColumn = DataStorage->GetColumn<FContentSourceColumn>(WidgetRow))
	{
		if (TSharedPtr<UE::Editor::ContentBrowser::IContentSource> ContentSourcePtr = ContentSourceColumn->ContentSource.Pin())
		{
			UE::Editor::ContentBrowser::FTableViewerInitParams InitParams;
			ContentSourcePtr->GetAssetViewInitParams(InitParams);
			// Reads the deprecated Columns, which a content source written before ColumnParams sets
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			if (InitParams.ColumnParams.IsEmpty())
			{
				for (const TWeakObjectPtr<const UScriptStruct>& Column : InitParams.Columns)
				{
					InitParams.ColumnParams.Add({ .Type = Column });
				}
			}
			PRAGMA_ENABLE_DEPRECATION_WARNINGS

			return SNew(SNavigableContentView)
				.TableViewMode(InitParams.TableViewMode)
				.Columns(InitParams.ColumnParams)
				.NameColumn(InitParams.NameColumn)
				.CellWidgetPurpose(InitParams.CellWidgetPurpose)
				.TileWidgetPurpose(InitParams.TileWidgetPurpose)
				.Storage(DataStorage)
				.QueryDescription(InitParams.QueryDescription)
				.ExcludedItems(InitParams.ExcludedItems)
				.Hierarchy(InitParams.Hierarchy)
				.ContentSource(ContentSourcePtr);
		}

	}

	return SNullWidget::NullWidget;
}

#undef LOCTEXT_NAMESPACE
