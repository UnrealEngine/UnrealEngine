// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/PackageReferenceWidget.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PackageReferenceWidget)

#define LOCTEXT_NAMESPACE "PackageReferenceWidget"

void UPackageReferenceWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using IUiProvider = UE::Editor::DataStorage::IUiProvider;

	// Show the inner row handle in the SRowDetails list view (Query Editor right-hand panel).
	DataStorageUi.RegisterWidgetFactory<FPackageReferenceWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("RowDetails", "Cell", "Large").GeneratePurposeID()),
		TColumn<FTypedElementPackageReference>());

	// Also use this widget when the column appears as a cell in the table viewer.
	DataStorageUi.RegisterWidgetFactory<FPackageReferenceWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FTypedElementPackageReference>());
}

FPackageReferenceWidgetConstructor::FPackageReferenceWidgetConstructor()
	: Super(FPackageReferenceWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FPackageReferenceWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	FNumberFormattingOptions NumberFormattingOptions;
	NumberFormattingOptions.SetUseGrouping(false);

	return SNew(SBox)
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
				.Text(Binder.BindData(&FTypedElementPackageReference::Row, [NumberFormattingOptions](const RowHandle& Row)
				{
					return FText::AsNumber(Row, &NumberFormattingOptions);
				}))
				.ToolTipText(Binder.BindData(&FTypedElementPackageReference::Row, [DataStorage](const RowHandle& Row)
				{
					if (const FTypedElementPackagePathColumn* PathColumn = DataStorage->GetColumn<FTypedElementPackagePathColumn>(Row))
					{
						return FText::FromString(PathColumn->Path);
					}
					return FText::GetEmpty();
				}))
		];
}

#undef LOCTEXT_NAMESPACE
