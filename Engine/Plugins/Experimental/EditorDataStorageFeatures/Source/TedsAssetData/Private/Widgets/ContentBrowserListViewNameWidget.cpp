// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/ContentBrowserListViewNameWidget.h"

#include "AssetThumbnail.h"
#include "AssetDefinition.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "TedsAssetDataColumns.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "FContentBrowserLabelAssetWidgetConstructor"

UE::Editor::DataStorage::IUiProvider::FPurposeID UContentBrowserListViewNameWidgetFactory::WidgetPurpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo(
			"ContentBrowser", "RowLabel", NAME_None).GeneratePurposeID());

void UContentBrowserListViewNameWidgetFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetPurpose(
		IUiProvider::FPurposeInfo("ContentBrowser", "RowLabel", NAME_None,
			IUiProvider::EPurposeType::UniqueByNameAndColumn,
			LOCTEXT("ContentBrowserLabelWidget_PurposeDescription", "Widget that display a Label + Thumbnail in the Content Browser."),
			IUiProvider::FPurposeInfo("General", "RowLabel", NAME_None).GeneratePurposeID()));
}

void UContentBrowserListViewNameWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FContentBrowserListViewNameWidgetConstructor>(
		DataStorageUi.FindPurpose(WidgetPurpose),
		TColumn<FNameColumn>() && (TColumn<FAssetTag>() || TColumn<FFolderTag>()));
}

FContentBrowserListViewNameWidgetConstructor::FContentBrowserListViewNameWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FContentBrowserListViewNameWidgetConstructor::FContentBrowserListViewNameWidgetConstructor(const UScriptStruct* TypeInfo)
	: FSimpleWidgetConstructor(TypeInfo)
{
}

TSharedPtr<SWidget> FContentBrowserListViewNameWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage->IsRowAvailable(TargetRow))
	{
		TSharedPtr<FTypedElementWidgetConstructor> OutThumbnailWidgetConstructorPtr;
		TSharedPtr<FTypedElementWidgetConstructor> OutLabelWidgetConstructorPtr;

		auto AssignThumbnailWidgetToColumn = [&OutThumbnailWidgetConstructorPtr] (TUniquePtr<FTypedElementWidgetConstructor> Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
		{
			OutThumbnailWidgetConstructorPtr = TSharedPtr<FTypedElementWidgetConstructor>(Constructor.Release());
			return false;
		};

		auto AssignLabelWidgetToColumn = [&OutLabelWidgetConstructorPtr] (TUniquePtr<FTypedElementWidgetConstructor> Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
		{
			OutLabelWidgetConstructorPtr = TSharedPtr<FTypedElementWidgetConstructor>(Constructor.Release());
			return false;
		};

		// TODO: Arguments need to be developed further to customize the Thumbnail Config if needed
		TArray<TWeakObjectPtr<const UScriptStruct>> ThumbnailColumns = GetThumbnailColumns();
		DataStorageUi->CreateWidgetConstructors(DataStorageUi->FindPurpose(DataStorageUi->GetGeneralWidgetPurposeID()),
			IUiProvider::EMatchApproach::ExactMatch, ThumbnailColumns, Arguments, AssignThumbnailWidgetToColumn);

		TArray<TWeakObjectPtr<const UScriptStruct>> LabelColumns = GetLabelColumns();
		DataStorageUi->CreateWidgetConstructors(DataStorageUi->FindPurpose(DataStorageUi->GetGeneralWidgetPurposeID()),
			IUiProvider::EMatchApproach::ExactMatch, LabelColumns, Arguments, AssignLabelWidgetToColumn);

		static const FMargin ColumnItemPadding(8, 0);
		constexpr float ThumbnailNameHorizontalPadding = 8.f;

		TSharedPtr<SWidget> ThumbnailWidget = SNullWidget::NullWidget;
		TSharedPtr<SWidget> LabelWidget = SNullWidget::NullWidget;

		if (OutThumbnailWidgetConstructorPtr)
		{
			ThumbnailWidget = DataStorageUi->ConstructWidget(WidgetRow, *OutThumbnailWidgetConstructorPtr, Arguments);
		}

		if (OutLabelWidgetConstructorPtr)
		{
			LabelWidget = DataStorageUi->ConstructWidget(WidgetRow, *OutLabelWidgetConstructorPtr, Arguments);
		}

		if (!ThumbnailWidget.IsValid())
		{
			ThumbnailWidget = SNullWidget::NullWidget;
		}

		if (!LabelWidget.IsValid())
		{
			LabelWidget = SNullWidget::NullWidget;
		}

		return SNew(SBox)
				.Padding(ColumnItemPadding)
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					[
						ThumbnailWidget.ToSharedRef()
					]

					+SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.Padding(ThumbnailNameHorizontalPadding, 0.f, 0.f, 0.f)
					.VAlign(VAlign_Center)
					[
						LabelWidget.ToSharedRef()
					]
				];
	}

	return SNullWidget::NullWidget;
}

TArray<TWeakObjectPtr<const UScriptStruct>> FContentBrowserListViewNameWidgetConstructor::GetThumbnailColumns()
{
	static TArray<TWeakObjectPtr<const UScriptStruct>> ThumbnailColumns({ TWeakObjectPtr(FAssetTag::StaticStruct()), TWeakObjectPtr(FFolderTag::StaticStruct()) });
	return ThumbnailColumns;
}

TArray<TWeakObjectPtr<const UScriptStruct>> FContentBrowserListViewNameWidgetConstructor::GetLabelColumns()
{
	static TArray<TWeakObjectPtr<const UScriptStruct>> LabelColumns({ TWeakObjectPtr(FNameColumn::StaticStruct()) });
	return LabelColumns;
}

#undef LOCTEXT_NAMESPACE
