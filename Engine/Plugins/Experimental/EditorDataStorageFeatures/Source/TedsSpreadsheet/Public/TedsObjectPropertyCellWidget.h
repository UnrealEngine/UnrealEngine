// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "TedsPinnedPropertyColumns.h"
#include "UObject/NameTypes.h"

#include "TedsObjectPropertyCellWidget.generated.h"

#define UE_API TEDSSPREADSHEET_API

/** Per-row scratch for FObjectPropertySorter */
USTRUCT()
struct FTedsObjectPropertySortScratch
{
	GENERATED_BODY()

	FString Text;
	bool bNumeric = false;
	double Number = 0.0;
};

USTRUCT()
struct FTedsObjectPropertyCellWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()
	
	UE_API FTedsObjectPropertyCellWidgetConstructor();
	
	UE_API FTedsObjectPropertyCellWidgetConstructor(FName InSourceToken, const TArray<FName>& InPropertyPath,
		const FText& InDisplayName, const FTedsGetPropertySources& InGetPropertySources,
		const FSimpleDelegate& InOnRequestRefresh = FSimpleDelegate(),
		const UE::Editor::DataStorage::IUiProvider::FPurposeInfo& InPropertyCellPurpose =
			UE::Editor::DataStorage::IUiProvider::FPurposeInfo("PropertyEditor", "Cell", "Inline"),
		const UE::Editor::DataStorage::FTedsIsStructFieldWritable& InIsFieldWritable = {});
	
	virtual ~FTedsObjectPropertyCellWidgetConstructor() override = default;
	
	UE_API virtual TSharedPtr<SWidget> CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	
	UE_API virtual FText CreateWidgetDisplayNameText(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle) const override;
	
	UE_API virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	
	UE_API virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> ConstructColumnSearchers(
		UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	
private:
	FName SourceToken;
	TArray<FName> PropertyPath;
	FText DisplayName;
	FTedsGetPropertySources GetPropertySources;
	// Lets the cell's built property node ask the owning spreadsheet to rebuild this cell, for a widget (e.g.
	// Optional's Set-to-Value/Clear buttons) whose own action changes its structure out from under itself
	FSimpleDelegate OnRequestRefresh;
	// The TEDS UI purpose to request the property widget from before falling back to inline text
	UE::Editor::DataStorage::IUiProvider::FPurposeInfo PropertyCellPurpose = 
		UE::Editor::DataStorage::IUiProvider::FPurposeInfo("PropertyEditor", "Cell", "Inline");
	UE::Editor::DataStorage::FTedsIsStructFieldWritable IsFieldWritable;
};

USTRUCT()
struct FTedsPinnedPropertyHeaderWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()
	
	UE_API FTedsPinnedPropertyHeaderWidgetConstructor();
	
	UE_API FTedsPinnedPropertyHeaderWidgetConstructor(const FText& InDisplayName, const FText& InToolTipText);
	
	virtual ~FTedsPinnedPropertyHeaderWidgetConstructor() override = default;
	
	UE_API virtual TSharedPtr<SWidget> CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	
private:
	FText DisplayName;
	FText ToolTipText;
};

#undef UE_API
