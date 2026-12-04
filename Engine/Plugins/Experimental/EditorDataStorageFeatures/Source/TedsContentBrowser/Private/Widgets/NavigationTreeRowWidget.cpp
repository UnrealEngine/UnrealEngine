// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationTreeRowWidget.h"

#include "ContentBrowserItemWidgetFactory.h"
#include "TedsTableViewerUtils.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigationTreeRowWidget)

#define LOCTEXT_NAMESPACE "NavigationTreeRowWidget"

UE::Editor::DataStorage::IUiProvider::FPurposeID UNavigationTreeRowWidgetFactory::GetWidgetPurpose()
{
	using namespace UE::Editor::DataStorage;
	return IUiProvider::FPurposeInfo("ContentBrowser", "NavigationTreeRow", NAME_None).GeneratePurposeID();
}

void UNavigationTreeRowWidgetFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	DataStorageUi.RegisterWidgetPurpose(
		IUiProvider::FPurposeInfo("ContentBrowser", "NavigationTreeRow", NAME_None,
			IUiProvider::EPurposeType::UniqueByName,
			LOCTEXT("NavigationTreeRow_PurposeDescription", "Widget that displays a row in the navigation tree of a Content Browser content source")));
}

void UNavigationTreeRowWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	// No row conditions, because the navigable rows of a content source can have any columns
	DataStorageUi.RegisterWidgetFactory<FNavigationTreeRowWidgetConstructor>(DataStorageUi.FindPurpose(GetWidgetPurpose()));
}

FNavigationTreeRowWidgetConstructor::FNavigationTreeRowWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FNavigationTreeRowWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage->IsRowAvailable(TargetRow))
	{
		return SNullWidget::NullWidget;
	}

	FAttributeBinder TargetRowBinder(TargetRow, DataStorage);
	const RowHandle ItemUiRow = TableViewerUtils::GetTableViewerRowUiRow(DataStorage, WidgetRow);

	const FContentSourceViewParamsColumn* ViewParamsColumn =
		DataStorage->GetColumn<FContentSourceViewParamsColumn>(TableViewerUtils::GetTableViewerUiRow(DataStorage, WidgetRow));
	const FSlateColor FolderColor = ViewParamsColumn ? ViewParamsColumn->FolderColor : FSlateColor::UseForeground();
	const TSharedPtr<SWidget> Label = DataStorageUi
		? TedsContentBrowser::Private::ConstructItemLabelWidget(
			*DataStorage,
			*DataStorageUi,
			TargetRow,
			WidgetRow,
			TedsContentBrowser::Private::FItemLabelLook{ .Font = FAppStyle::GetFontStyle("NormalFont") })
		: TSharedPtr<SWidget>();

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SImage)
			.Image_Lambda([DataStorage, ItemUiRow]()
			{
				return FAppStyle::GetBrush(DataStorage->HasColumns<FExpandedInUITag>(ItemUiRow) ? "Icons.FolderOpen" : "Icons.FolderClosed");
			})
			.ColorAndOpacity(TargetRowBinder.BindData(&FSlateColorColumn::Color, FolderColor))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			Label ? Label.ToSharedRef() : SNullWidget::NullWidget
		];
}

#undef LOCTEXT_NAMESPACE
