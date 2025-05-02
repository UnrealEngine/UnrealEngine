// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/NameWidget.h"

#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Internationalization/Internationalization.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NameWidget"

namespace UE::Editor::DataStorage
{
	//
	// No slash
	//

	FText FNameWidgetSorter_NoSlash::GetShortName() const
	{
		return LOCTEXT("FNameWidgetSorter_NoSlashName", "No slash");
	}
	
	int32 FNameWidgetSorter_NoSlash::Compare(const FNameColumn& Left, const FNameColumn& Right) const
	{
		FString LeftString = Left.Name.ToString();
		LeftString.RemoveFromStart(TEXT("/"));
		
		FString RightString = Right.Name.ToString();
		RightString.RemoveFromStart(TEXT("/"));
		
		return LeftString.Compare(RightString, ESearchCase::IgnoreCase);
	}

	FPrefixInfo FNameWidgetSorter_NoSlash::CalculatePrefix(const FNameColumn& Column, uint32 ByteIndex) const
	{
		FString String = Column.Name.ToString();
		String.RemoveFromStart(TEXT("/"));
		return CreateSortPrefix(ByteIndex, TSortStringView(FSortCaseInsensitive{}, String));
	}




	//
	// With slash
	//

	FText FNameWidgetSorter_WithSlash::GetShortName() const
	{
		return LOCTEXT("FNameWidgetSorter_WithSlashName", "With slash");
	}
	
	int32 FNameWidgetSorter_WithSlash::Compare(const FNameColumn& Left, const FNameColumn& Right) const
	{
		return Left.Name.Compare(Right.Name);
	}

	FPrefixInfo FNameWidgetSorter_WithSlash::CalculatePrefix(const FNameColumn& Column, uint32 ByteIndex) const
	{
		return CreateSortPrefix(ByteIndex, TSortNameView(FSortByName{}, Column.Name));
	}
} // namespace UE::Editor::DataStorage

void UNameWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FNameWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FNameColumn>());
}

FNameWidgetConstructor::FNameWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FNameWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	UE::Editor::DataStorage::FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
				.Text(Binder.BindText(&FNameColumn::Name))
				.ToolTipText(Binder.BindText(&FNameColumn::Name));
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FNameWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	return TArray<TSharedPtr<const FColumnSorterInterface>>(
		{
			MakeShared<FNameWidgetSorter_NoSlash>(),
			MakeShared<FNameWidgetSorter_WithSlash>()
		});
}

#undef LOCTEXT_NAMESPACE
