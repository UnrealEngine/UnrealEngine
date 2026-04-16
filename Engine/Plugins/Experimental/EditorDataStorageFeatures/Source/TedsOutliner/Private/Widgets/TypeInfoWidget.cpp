// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/TypeInfoWidget.h"

#include "SceneOutlinerHelpers.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Styling/SlateIconFinder.h"
#include "TedsOutlinerHelpers.h"
#include "TedsTableViewerUtils.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Images/SImage.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TypeInfoWidget)

#define LOCTEXT_NAMESPACE "TypeInfoWidget"

namespace UE::Editor::DataStorage
{
	FText FTypeInfoWidgetSorter::GetShortName() const
	{
		return LOCTEXT("TypeInfoWidgetSorter", "Type Info Sorter");
	}

	int32 FTypeInfoWidgetSorter::Compare(const FTypedElementClassTypeInfoColumn& Left, const FTypedElementClassTypeInfoColumn& Right) const
	{
		return Left.TypeInfo->GetName().Compare(Right.TypeInfo->GetName(), ESearchCase::IgnoreCase);
	}

	FPrefixInfo FTypeInfoWidgetSorter::CalculatePrefix(const FTypedElementClassTypeInfoColumn& Column, uint32 ByteIndex) const
	{
		TObjectPtr<const UClass> TypeInfoPtr = Column.TypeInfo.Get();
		FString TypeInfoName = TypeInfoPtr ? TypeInfoPtr->GetName() : TEXT("NULL");
		return CreateSortPrefix(ByteIndex, TSortStringView(FSortCaseInsensitive{}, TypeInfoName));
	}

	void FTypeInfoWidgetSearcher::GetSearchableString(FString& SearchableString, const ICoreProvider& Storage, const FTypedElementClassTypeInfoColumn& Column) const
	{
		if (const TWeakObjectPtr<const UClass> TypeInfo = Column.TypeInfo; TypeInfo.IsValid())
		{
			SearchableString = TypeInfo->GetName();
		}
	}

}


void UTypeInfoWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FTypeInfoWidgetConstructor>(DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FTypedElementClassTypeInfoColumn>());

}

FTypeInfoWidgetConstructor::FTypeInfoWidgetConstructor()
	: Super(FTypeInfoWidgetConstructor::StaticStruct())
{
}

FTypeInfoWidgetConstructor::FTypeInfoWidgetConstructor(const UScriptStruct* InTypeInfo)
	: Super(InTypeInfo)
{
	
}

TSharedPtr<SWidget> FTypeInfoWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	bool bUseIcon = false;
	
	// Check if the caller provided metadata to use an icon widget
	UE::Editor::DataStorage::FMetaDataEntryView MetaDataEntryView = Arguments.FindGeneric("TypeInfoWidget_bUseIcon");
	if(MetaDataEntryView.IsSet())
	{
		check(MetaDataEntryView.IsType<bool>());

		bUseIcon = *MetaDataEntryView.TryGetExact<bool>();
	}
	
	if(bUseIcon)
	{
		return SNew(SImage)
					.DesiredSizeOverride(FVector2D(16.f, 16.f))
					.ColorAndOpacity(FSlateColor::UseForeground())
					// Icon doesn't really change post creation so this doesn't need to be an attribute
					.Image(UE::Editor::DataStorage::TableViewerUtils::GetIconForRow(DataStorage, TargetRow));
	}
	else
	{
		return SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(8, 0, 0, 0)
					[
						CreateTextWidget(DataStorage, TargetRow, WidgetRow)
					];
	}
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FTypeInfoWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	return TArray<TSharedPtr<const FColumnSorterInterface>>(
		{
			MakeShared<FTypeInfoWidgetSorter>()
		});
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> FTypeInfoWidgetConstructor::ConstructColumnSearchers(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	return TArray<TSharedPtr<const FColumnSearcherInterface>>(
		{
			MakeShared<FTypeInfoWidgetSearcher>()
		});
}

TSharedRef<SWidget> FTypeInfoWidgetConstructor::CreateTextWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;
	// Check if we have a hyperlink for this object
	if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(TargetRow))
	{
		if (TSharedPtr<SWidget> HyperlinkWidget = SceneOutliner::FSceneOutlinerHelpers::GetClassHyperlink(ObjectColumn->Object.Get()))
		{
			return HyperlinkWidget.ToSharedRef();
		}
	}

	FAttributeBinder Binder(TargetRow, DataStorage);

	// If not, we simply show a text block with the type
	TSharedPtr<STextBlock> TextBlock = SNew(STextBlock)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(Binder.BindData(&FTypedElementClassTypeInfoColumn::TypeInfo, [](TWeakObjectPtr<const UClass> InTypeInfo)
							{
								if (TObjectPtr<const UClass> TypeInfoPtr = InTypeInfo.Get())
								{
									return TypeInfoPtr->GetDisplayNameText();
								}
								return FText::GetEmpty();
							}))
						.HighlightText(UE::Editor::Outliner::Helpers::GetHighlightTextAttribute(DataStorage, WidgetRow));
	
	return TextBlock.ToSharedRef();
}

#undef LOCTEXT_NAMESPACE
