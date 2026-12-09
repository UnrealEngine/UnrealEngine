// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Queries/Conditions.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TedsSpreadsheetCellWidget.generated.h"

#define UE_API TEDSSPREADSHEET_API

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
} // namespace UE::Editor::DataStorage

class UScriptStruct;
class FProperty;

namespace UE::Editor::DataStorage
{
	/**
	 * Reads/writes a column's single property as plain text (e.g. "42" and not the "(TestInt=42)" form)
	 */
	struct FSpreadsheetCellValue
	{
		// Bare text of the column's single property, or empty if unavailable
		static UE_API FString GetText(ICoreProvider* Storage, RowHandle Row, const UScriptStruct* ColumnType);

		// Parses bare text into the column's single property (invalid input is rejected by the property) and stamps
		// FTypedElementSyncBackToWorldTag on the row
		static UE_API bool SetText(ICoreProvider* Storage, RowHandle Row, const UScriptStruct* ColumnType, const FString& NewValue);
		
		// The column's property, null if it has zero or more than one
		static UE_API const FProperty* GetSingleProperty(const UScriptStruct* ColumnType);
	};
} // namespace UE::Editor::DataStorage

UCLASS(MinimalAPI)
class UTedsSpreadsheetCellWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UTedsSpreadsheetCellWidgetFactory() override = default;

	UE_API virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	UE_API virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	
	static UE_API UE::Editor::DataStorage::IUiProvider::FPurposeID GetSpreadsheetCellPurposeID();

	static UE_API UE::Editor::DataStorage::IUiProvider::FPurposeID GetSpreadsheetDefaultCellPurposeID();
};

/**
 * A cell widget for the TEDS spreadsheet viewer that displays a column's single property as text and allows inline editing of it
 */
USTRUCT()
struct FTedsSpreadsheetCellWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	UE_API FTedsSpreadsheetCellWidgetConstructor();
	virtual ~FTedsSpreadsheetCellWidgetConstructor() override = default;

	using FTypedElementWidgetConstructor::GetQueryConditions;

	UE_API virtual TConstArrayView<const UScriptStruct*> GetAdditionalColumnsList() const override;
	UE_API virtual const UE::Editor::DataStorage::Queries::FConditions* GetQueryConditions(const UE::Editor::DataStorage::ICoreProvider* Storage) const override;

	UE_API virtual FText CreateWidgetDisplayNameText(
		UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle Row) const override;

	UE_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

protected:
	// The column this cell widget is matched against
	UE::Editor::DataStorage::Queries::FConditions MatchedColumn;
};

#undef UE_API
