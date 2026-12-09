// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsSpreadsheetCellWidget.h"

#include "Columns/SlateDelegateColumns.h"
#include "Columns/TedsSpreadsheetColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsSpreadsheetCellWidget)

#define LOCTEXT_NAMESPACE "TedsSpreadsheetCellWidget"

namespace UE::Editor::DataStorage::SpreadsheetCell::Private
{
	const FProperty* GetSingleProperty(const UScriptStruct* ColumnType)
	{
		if (ColumnType)
		{
			TFieldIterator<FProperty> It(ColumnType, EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated);
			if (It)
			{
				if (const FProperty* First = *It)
				{
					++It;
					if (!It)
					{
						return First;
					}
				}
			}
		}
		return nullptr;
	}

	FText GetCellText(ICoreProvider* Storage, RowHandle Row, const UScriptStruct* ColumnType)
	{
		if (Storage && Storage->IsRowAssigned(Row))
		{
			const FProperty* Property = GetSingleProperty(ColumnType);
			void* ColumnData = Storage->GetColumnData(Row, ColumnType);
			if (Property && ColumnData)
			{
				const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(ColumnData);
				
				FString Out;
				Property->ExportTextItem_Direct(Out, ValuePtr, /*DefaultValue*/ nullptr, /*Parent*/ nullptr, PPF_None);
				return FText::FromString(Out);
			}
		}
		return FText::GetEmpty();
	}

	bool SetCellText(ICoreProvider* Storage, RowHandle Row, const UScriptStruct* ColumnType, const FString& NewValue)
	{
		if (Storage && Storage->IsRowAssigned(Row))
		{
			const FProperty* Property = GetSingleProperty(ColumnType);
			void* ColumnData = Storage->GetColumnData(Row, ColumnType);
			if (Property && ColumnData)
			{
				void* ValuePtr = Property->ContainerPtrToValuePtr<void>(ColumnData);
				if (!Property->ImportText_Direct(*NewValue, ValuePtr, /*Parent*/ nullptr, PPF_None))
				{
					return false;
				}

				Storage->AddColumn<FTypedElementSyncBackToWorldTag>(Row);

				return true;
			}
		}
		return false;
	}
	
	/**
	 * Inline-editable text cell bound to a single column property
	 */
	class STedsSpreadsheetCellTextWidget : public SInlineEditableTextBlock
	{
	public:
		SLATE_BEGIN_ARGS(STedsSpreadsheetCellTextWidget)
			: _DataStorage(nullptr)
			, _DataRow(InvalidRowHandle)
			, _WidgetRow(InvalidRowHandle)
			, _ColumnType(nullptr)
			, _MetaData(nullptr)
		{}
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, DataRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
			SLATE_ARGUMENT(const UScriptStruct*, ColumnType)
			SLATE_ARGUMENT(const UE::Editor::DataStorage::FMetaDataView*, MetaData)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			DataStorage = InArgs._DataStorage;
			DataRow = InArgs._DataRow;
			WidgetRow = InArgs._WidgetRow;
			ColumnType = InArgs._ColumnType;

			bool bEditable = true;
			if (InArgs._MetaData)
			{
				FMetaDataEntryView MetaDataEntryView = InArgs._MetaData->FindForColumn(ColumnType, IsEditableName);
				if (const bool* EditableMetaDataPtr = MetaDataEntryView.TryGetExact<bool>())
				{
					bEditable = *EditableMetaDataPtr;
				}
			}
			bEditable &= !DataStorage->HasColumns<FSpreadsheetCellReadOnlyTag>(WidgetRow);

			FAttributeBinder WidgetRowBinder(WidgetRow, DataStorage);

			SInlineEditableTextBlock::Construct(
				SInlineEditableTextBlock::FArguments()
				.Text(this, &STedsSpreadsheetCellTextWidget::GetValueText)
				.ToolTipText(this, &STedsSpreadsheetCellTextWidget::GetValueText)
				.OnTextCommitted(this, &STedsSpreadsheetCellTextWidget::HandleTextCommitted)
				.IsSelected(WidgetRowBinder.BindEvent(&FExternalWidgetSelectionColumn::IsSelected))
				.IsReadOnly(!bEditable)
				.DoubleSelectDelay(0.0f)
			);
			
			DataStorage->AddColumn<FWidgetEnterEditModeColumn>(WidgetRow, FWidgetEnterEditModeColumn{
				.OnEnterEditMode = MakeShared<FSimpleDelegate>(FSimpleDelegate::CreateSP(this, &STedsSpreadsheetCellTextWidget::EnterEditingMode))
			});
		}
		
		virtual ~STedsSpreadsheetCellTextWidget() override = default;
		
	private:
		FText GetValueText() const
		{
			return GetCellText(DataStorage, DataRow, ColumnType.Get());
		}
		
		void HandleTextCommitted(const FText& NewText, ETextCommit::Type CommitType)
		{
			if (CommitType != ETextCommit::OnCleared)
			{
				SetCellText(DataStorage, DataRow, ColumnType.Get(), NewText.ToString());
			}
		}
		
		ICoreProvider* DataStorage = nullptr;
		RowHandle DataRow = InvalidRowHandle;
		RowHandle WidgetRow = InvalidRowHandle;
		TWeakObjectPtr<const UScriptStruct> ColumnType;
	};
} // namespace UE::Editor::DataStorage::SpreadsheetCell::Private

template<>
struct TWidgetTypeTraits<UE::Editor::DataStorage::SpreadsheetCell::Private::STedsSpreadsheetCellTextWidget>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

//
// UTedsSpreadsheetCellWidgetFactory
//

UE::Editor::DataStorage::IUiProvider::FPurposeID UTedsSpreadsheetCellWidgetFactory::GetSpreadsheetCellPurposeID()
{
	return UE::Editor::DataStorage::IUiProvider::FPurposeInfo("Spreadsheet", "Cell", NAME_None).GeneratePurposeID();
}

UE::Editor::DataStorage::IUiProvider::FPurposeID UTedsSpreadsheetCellWidgetFactory::GetSpreadsheetDefaultCellPurposeID()
{
	return UE::Editor::DataStorage::IUiProvider::FPurposeInfo("Spreadsheet", "Cell", "Default").GeneratePurposeID();
}

void UTedsSpreadsheetCellWidgetFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	
	DataStorageUi.RegisterWidgetPurpose(
		IUiProvider::FPurposeInfo("Spreadsheet", "Cell", "Default",
			IUiProvider::EPurposeType::Generic,
			NSLOCTEXT("TedsSpreadsheetCellWidget", "SpreadsheetDefaultCellPurpose",
				"Fallback generic editable cell widget for any TEDS spreadsheet column."),
			DataStorageUi.GetDefaultWidgetPurposeID()));
	
	DataStorageUi.RegisterWidgetPurpose(
		IUiProvider::FPurposeInfo("Spreadsheet", "Cell", NAME_None,
			IUiProvider::EPurposeType::UniqueByNameAndColumn,
			NSLOCTEXT("TedsSpreadsheetCellWidget", "SpreadsheetCellPurpose",
				"Column-specific cell widgets for the TEDS spreadsheet viewer."),
			GetSpreadsheetDefaultCellPurposeID()));
}

void UTedsSpreadsheetCellWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	
	DataStorageUi.RegisterWidgetFactory(DataStorageUi.FindPurpose(GetSpreadsheetDefaultCellPurposeID()),
		FTedsSpreadsheetCellWidgetConstructor::StaticStruct());
}

//
// FTedsSpreadsheetCellWidgetConstructor
//

FTedsSpreadsheetCellWidgetConstructor::FTedsSpreadsheetCellWidgetConstructor()
	: Super(FTedsSpreadsheetCellWidgetConstructor::StaticStruct())
{
}

TConstArrayView<const UScriptStruct*> FTedsSpreadsheetCellWidgetConstructor::GetAdditionalColumnsList() const
{
	using namespace UE::Editor::DataStorage;
	
	static TTypedElementColumnTypeList<FTypedElementRowReferenceColumn, FTypedElementScriptStructTypeInfoColumn> Columns;
	return Columns;
}

const UE::Editor::DataStorage::Queries::FConditions* FTedsSpreadsheetCellWidgetConstructor::GetQueryConditions(
	const UE::Editor::DataStorage::ICoreProvider* Storage) const
{
	if (MatchedColumn.IsCompiled() && !MatchedColumn.IsEmpty())
	{
		return &MatchedColumn;
	}
	return nullptr;
}

FText FTedsSpreadsheetCellWidgetConstructor::CreateWidgetDisplayNameText(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	
	if (const FTypedElementScriptStructTypeInfoColumn* TypeInfoColumn = DataStorage->GetColumn<FTypedElementScriptStructTypeInfoColumn>(Row))
	{
		return DescribeColumnType(TypeInfoColumn->TypeInfo.Get());
	}
	if (MatchedColumn.IsCompiled() && !MatchedColumn.IsEmpty())
	{
		return DescribeColumnType(MatchedColumn.GetColumns()[0].Get());
	}

	return FText::GetEmpty();
}

TSharedPtr<SWidget> FTedsSpreadsheetCellWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::SpreadsheetCell::Private;

	if (const FTypedElementScriptStructTypeInfoColumn* TypeInfoColumn = DataStorage->GetColumn<FTypedElementScriptStructTypeInfoColumn>(WidgetRow))
	{
		const TWeakObjectPtr<const UScriptStruct> ColumnTypeInfo = TypeInfoColumn->TypeInfo;

		if (ColumnTypeInfo.IsValid())
		{
			MatchedColumn = FConditions(TColumn(ColumnTypeInfo)).Compile(FEditorStorageQueryConditionCompileContext(DataStorage));

			if (GetSingleProperty(ColumnTypeInfo.Get()) != nullptr)
			{
				return SNew(STedsSpreadsheetCellTextWidget)
					.DataStorage(DataStorage)
					.DataRow(TargetRow)
					.WidgetRow(WidgetRow)
					.ColumnType(ColumnTypeInfo.Get())
					.MetaData(&Arguments);
			}

			// Multi-property column, fall back to a read-only view
			FAttributeBinder Binder(TargetRow, DataStorage);
			return SNew(STextBlock)
				.Text(Binder.BindColumnData(ColumnTypeInfo, [](const TWeakObjectPtr<const UScriptStruct>& InTypeInfo, const void* InData)
				{
					if (InTypeInfo.IsValid())
					{
						if (InData)
						{
							FString Label;
							InTypeInfo->ExportText(Label, InData, InData, nullptr, PPF_None, nullptr);
							return FText::FromString(Label);
						}
						return FText::Format(LOCTEXT("ColumnNotFoundText", "Column {0} not found on row"), InTypeInfo->GetDisplayNameText());
					}
					return LOCTEXT("MissingTypeInfoText", "Missing type info for column");
				}));
		}
	}

	return SNullWidget::NullWidget;
}

//
// FSpreadsheetCellValue
//

FString UE::Editor::DataStorage::FSpreadsheetCellValue::GetText(ICoreProvider* Storage, RowHandle Row, const UScriptStruct* ColumnType)
{
	return SpreadsheetCell::Private::GetCellText(Storage, Row, ColumnType).ToString();
}

bool UE::Editor::DataStorage::FSpreadsheetCellValue::SetText(ICoreProvider* Storage, RowHandle Row, const UScriptStruct* ColumnType, const FString& NewValue)
{
	if (SpreadsheetCell::Private::GetSingleProperty(ColumnType) == nullptr)
	{
		return false;
	}

	return SpreadsheetCell::Private::SetCellText(Storage, Row, ColumnType, NewValue);
}

const FProperty* UE::Editor::DataStorage::FSpreadsheetCellValue::GetSingleProperty(const UScriptStruct* ColumnType)
{
	return SpreadsheetCell::Private::GetSingleProperty(ColumnType);
}

#undef LOCTEXT_NAMESPACE
