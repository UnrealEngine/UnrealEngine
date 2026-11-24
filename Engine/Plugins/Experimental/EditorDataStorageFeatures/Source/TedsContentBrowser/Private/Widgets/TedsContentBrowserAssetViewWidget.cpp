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

			return SNew(SNavigableContentView)
				.TableViewMode(InitParams.TableViewMode)
				.Columns(InitParams.Columns)
				.CellWidgetPurpose(InitParams.CellWidgetPurpose)
				.Storage(DataStorage)
				.QueryDescription(InitParams.QueryDescription)
				.Hierarchy(InitParams.Hierarchy)
				.OnItemDoubleClicked(InitParams.OnItemDoubleClicked)
				.OnContextMenuOpening(InitParams.OnContextMenuOpening)
				.GetItemLabel(InitParams.GetItemLabel)
				.ShouldShowItem(InitParams.ShouldShowItem);
		}

	}

	return SNullWidget::NullWidget;
}

#undef LOCTEXT_NAMESPACE
