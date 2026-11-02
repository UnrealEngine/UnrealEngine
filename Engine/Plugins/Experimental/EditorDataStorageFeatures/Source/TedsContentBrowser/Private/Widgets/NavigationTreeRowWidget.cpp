// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationTreeRowWidget.h"

#include "TedsTableViewerUtils.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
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
			IUiProvider::EPurposeType::UniqueByNameAndColumn,
			LOCTEXT("NavigationTreeRow_PurposeDescription", "Widget that displays a row in the navigation tree of a Content Browser content source")));
}

void UNavigationTreeRowWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FNavigationTreeRowWidgetConstructor>(
		DataStorageUi.FindPurpose(GetWidgetPurpose()),
		TColumn<FTypedElementLabelColumn>());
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
			.ColorAndOpacity(TargetRowBinder.BindData(&FSlateColorColumn::Color, FSlateColor::UseForeground()))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(TargetRowBinder.BindText(&FTypedElementLabelColumn::Label))
		];
}

#undef LOCTEXT_NAMESPACE
