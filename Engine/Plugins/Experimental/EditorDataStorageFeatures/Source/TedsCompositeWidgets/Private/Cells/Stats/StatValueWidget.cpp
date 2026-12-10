// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cells/Stats/StatValueWidget.h"

#include "Elements/Columns/StatColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsAlertColumns.h"
#include "Widgets/SBoxPanel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StatValueWidget)

#define LOCTEXT_NAMESPACE "StatValueWidget"

namespace UE::Editor::DataStorage::Private
{
	static const FMargin StatValueSpacing(4.0f, 0.0f, 0.0f, 0.0f);
} // namespace UE::Editor::DataStorage::Private

UE::Editor::DataStorage::IUiProvider::FPurposeID FStatValueWidgetConstructor::GetPurposeID()
{
	return GetPurposeInfo().GeneratePurposeID();
}

UE::Editor::DataStorage::IUiProvider::FPurposeInfo FStatValueWidgetConstructor::GetPurposeInfo()
{
	using namespace UE::Editor::DataStorage;
	return IUiProvider::FPurposeInfo("General", "Cell", "StatValue", IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("StatValuePurpose", "Shows the value a statistic carries, whichever column holds it."));
}

FStatValueWidgetConstructor::FStatValueWidgetConstructor()
	: Super(FStatValueWidgetConstructor::StaticStruct())
{
}

FText FStatValueWidgetConstructor::CreateWidgetDisplayNameText(
	UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle Row) const
{
	return LOCTEXT("StatValueDisplayName", "Value");
}

TSharedPtr<SWidget> FStatValueWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	// The name labels the statistic, the description explains it and alerts are shown on their own, so everything else on the
	// row is a value.
	const UScriptStruct* const NonValueColumns[] =
	{
		FStatNameColumn::StaticStruct(),
		FStatDescriptionColumn::StaticStruct(),
		Columns::FAlertColumn::StaticStruct(),

		Columns::FChildAlertColumn::StaticStruct() };
	TArray<TWeakObjectPtr<const UScriptStruct>> ValueColumns;
	DataStorage->ListColumns(TargetRow,
		[&NonValueColumns, &ValueColumns](const UScriptStruct& ColumnType)
		{
			if (!MakeArrayView(NonValueColumns).Contains(&ColumnType))
			{
				ValueColumns.Add(&ColumnType);
			}
		});

	// A value column without a widget shows as nothing, as the fallback that dumps a column as text sits below this purpose.
	const RowHandle CellPurposeRow = DataStorageUi->FindPurpose(DataStorageUi->GetGeneralWidgetPurposeID());
	const TableHandle WidgetTable = DataStorageUi->GetWidgetTable();

	TSharedRef<SHorizontalBox> Values = SNew(SHorizontalBox);
	DataStorageUi->CreateWidgetConstructors(CellPurposeRow, IUiProvider::EMatchApproach::LongestMatch, ValueColumns, Arguments,
		[DataStorage, DataStorageUi, TargetRow, WidgetTable, &Arguments, &Values](
			IUiProvider::FWidgetConstructorPtr Constructor,
			TConstArrayView<TWeakObjectPtr<const UScriptStruct>> /*MatchedColumns*/)
		{
			// The widget table deletes its rows once the widget they describe is gone, so only a constructor that produced
			// nothing has to be undone by hand.
			const RowHandle ValueRow = DataStorage->AddRow(WidgetTable);
			DataStorage->ChangeColumns(ValueRow).AddData(FTypedElementRowReferenceColumn{ .Row = TargetRow }).Commit();

			if (TSharedPtr<SWidget> Widget = DataStorageUi->ConstructWidget(ValueRow, *Constructor, Arguments))
			{
				Values->AddSlot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(Private::StatValueSpacing)
					[
						Widget.ToSharedRef()
					];
			}
			else
			{
				DataStorage->RemoveRow(ValueRow);
			}
			return true;
		});

	return Values;
}

#undef LOCTEXT_NAMESPACE
