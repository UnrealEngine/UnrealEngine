// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContentBrowserItemWidgets.h"

#include "ContentBrowserItemWidgetFactory.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Internationalization/BreakIterator.h"
#include "Misc/ComparisonUtility.h"
#include "Styling/AppStyle.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataWidgetColumns.h"
#include "TedsTableViewerUtils.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ContentBrowserItemWidgets)
#include UE_INLINE_GENERATED_CPP_BY_NAME(ContentBrowserItemWidgetFactory)

#define LOCTEXT_NAMESPACE "ContentBrowserItemWidgets"

namespace UE::Editor::ContentBrowser
{
	DataStorage::IUiProvider::FPurposeID GetItemLabelPurpose()
	{
		return DataStorage::IUiProvider::FPurposeInfo("ContentBrowser", "Item", "Label").GeneratePurposeID();
	}

	TSharedRef<STextBlock> MakeItemTextWidget(DataStorage::ICoreProvider* Storage, DataStorage::RowHandle WidgetRow, TAttribute<FText> Text)
	{
		using namespace UE::Editor::DataStorage;

		const FTextOverflowPolicyColumn_Experimental* OverflowPolicyColumn = Storage->GetColumn<FTextOverflowPolicyColumn_Experimental>(WidgetRow);
		const ETextOverflowPolicy OverflowPolicy = OverflowPolicyColumn ? OverflowPolicyColumn->OverflowPolicy : ETextOverflowPolicy::Ellipsis;
		// The name of a tile wraps over its lines, as the name of SAssetTileItem
		const bool bWrapsText = OverflowPolicy == ETextOverflowPolicy::MultilineEllipsis;
		FAttributeBinder WidgetRowBinder(WidgetRow, Storage);
		return SNew(STextBlock)
			.Font(WidgetRowBinder.BindData(&FFontStyleColumn_Experimental::FontInfo, FAppStyle::GetFontStyle("NormalFont")))
			.ColorAndOpacity(WidgetRowBinder.BindEventAttribute(&FOnGetWidgetColorAndOpacityColumn_Experimental::OnGetWidgetColorAndOpacity, FSlateColor::UseForeground()))
			.Visibility(WidgetRowBinder.BindData(&FWidgetVisibilityColumn_Experimental::Visibility, EVisibility::Visible))
			.OverflowPolicy(OverflowPolicy)
			.AutoWrapText(bWrapsText)
			// A name with no camel case break, such as a long Verse identifier, still wraps
			.WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
			.LineBreakPolicy(bWrapsText ? TSharedPtr<IBreakIterator>(FBreakIterator::CreateCamelCaseBreakIterator()) : TSharedPtr<IBreakIterator>())
			.Text(MoveTemp(Text));
	}

	TSharedRef<STextBlock> MakeItemLabelWidget(DataStorage::ICoreProvider* Storage, DataStorage::RowHandle WidgetRow, TAttribute<FText> Label)
	{
		TSharedRef<STextBlock> LabelWidget = MakeItemTextWidget(Storage, WidgetRow, MoveTemp(Label));
		// The search text, as SAssetView highlights it in the names
		LabelWidget->SetHighlightText(DataStorage::TableViewerUtils::GetHighlightTextAttribute(Storage, WidgetRow));
		return LabelWidget;
	}

	TSharedRef<SWidget> MakeTextCellWidget(TAttribute<FText> Text)
	{
		return SNew(STextBlock)
			.Text(MoveTemp(Text))
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis);
	}

	FNavigableRowsFirstSorter::FNavigableRowsFirstSorter(FName InIdentifier, FText InShortName)
		: Identifier(InIdentifier)
		, ShortName(MoveTemp(InShortName))
	{
	}

	FText FNavigableRowsFirstSorter::GetShortName() const
	{
		return ShortName;
	}

	FName FNavigableRowsFirstSorter::GetIdentifier() const
	{
		return Identifier;
	}

	int32 FNavigableRowsFirstSorter::OnCompare(
		const DataStorage::ICoreProvider& Storage,
		DataStorage::RowHandle Left,
		const FContentBrowserSortScratch& LeftScratch,
		DataStorage::RowHandle Right,
		const FContentBrowserSortScratch& RightScratch) const
	{
		if (LeftScratch.bIsNavigable != RightScratch.bIsNavigable)
		{
			return LeftScratch.bIsNavigable ? -1 : 1;
		}

		// Rows without a text sort last
		if (LeftScratch.Text.IsEmpty() != RightScratch.Text.IsEmpty())
		{
			return LeftScratch.Text.IsEmpty() ? 1 : -1;
		}

		// The compare of the names in FAssetViewSortManager, which ignores the case and puts "Item2" before "Item10"
		return UE::ComparisonUtility::CompareWithNumericSuffix(LeftScratch.Text, RightScratch.Text);
	}
}

namespace TedsContentBrowser::Private
{
	TSharedPtr<SWidget> ConstructItemLabelWidget(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::IUiProvider& StorageUi,
		UE::Editor::DataStorage::RowHandle Row,
		UE::Editor::DataStorage::RowHandle ParentWidgetRow,
		const FItemLabelLook& Look)
	{
		using namespace UE::Editor::DataStorage;

		return StorageUi.ConstructWidget(
			StorageUi.FindPurpose(UE::Editor::ContentBrowser::GetItemLabelPurpose()),
			IUiProvider::EMatchApproach::LongestMatch,
			Row,
			FMetaDataView(),
			[&Storage, &Look, ParentWidgetRow](const FTypedElementWidgetConstructor&, RowHandle WidgetRow, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
			{
				Storage.ChangeColumns(WidgetRow)
					.AddData(FFontStyleColumn_Experimental{ .FontInfo = Look.Font },
						FTextOverflowPolicyColumn_Experimental{ .OverflowPolicy = Look.OverflowPolicy })
					.Commit();
				if (Look.OnGetColor.IsBound())
				{
					Storage.ChangeColumns(WidgetRow)
						.AddData(FOnGetWidgetColorAndOpacityColumn_Experimental{
							.OnGetWidgetColorAndOpacity = MakeShared<FOnGetWidgetColorAndOpacity>(Look.OnGetColor) })
						.Commit();
				}
				if (Storage.IsRowAvailable(ParentWidgetRow))
				{
					Storage.SetParentRow(Storage.FindHierarchyByName(TableViewerUtils::GetWidgetHierarchyName()), WidgetRow, ParentWidgetRow);
				}
			});
	}
}

void UContentBrowserItemWidgetFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;

	DataStorageUi.RegisterWidgetPurpose(IUiProvider::FPurposeInfo("ContentBrowser", "Item", "Label",
		IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("ItemLabel_PurposeDescription", "The label of an item in the view of a content source")));
}

void UContentBrowserItemWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	// The rows which ReadLabel reads. A constructor with no conditions fails to register, because the purpose is UniqueByNameAndColumn
	DataStorageUi.RegisterWidgetFactory<FContentBrowserItemLabelWidgetConstructor>(
		DataStorageUi.FindPurpose(UE::Editor::ContentBrowser::GetItemLabelPurpose()),
		TColumn<FTypedElementLabelColumn>() || TColumn<FAssetNameColumn>());
}

FContentBrowserItemLabelWidgetConstructor::FContentBrowserItemLabelWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FString FContentBrowserItemLabelWidgetConstructor::ReadLabel(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row)
{
	if (const FTypedElementLabelColumn* LabelColumn = Storage.GetColumn<FTypedElementLabelColumn>(Row))
	{
		return LabelColumn->Label;
	}
	const FAssetNameColumn* AssetName = Storage.GetColumn<FAssetNameColumn>(Row);
	return AssetName ? TedsAssetDataHelper::RemoveSlashFromStart(AssetName->Name.ToString()) : FString();
}

TSharedPtr<SWidget> FContentBrowserItemLabelWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	// A label can change while its row stays, such as after a rename
	return UE::Editor::ContentBrowser::MakeItemLabelWidget(
		DataStorage,
		WidgetRow,
		TAttribute<FText>::CreateLambda([DataStorage, TargetRow]()
		{
			return FText::FromString(ReadLabel(*DataStorage, TargetRow));
		}));
}

#undef LOCTEXT_NAMESPACE
