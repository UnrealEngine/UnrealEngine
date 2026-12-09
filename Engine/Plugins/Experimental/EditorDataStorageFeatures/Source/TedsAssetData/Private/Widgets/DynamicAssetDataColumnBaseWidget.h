// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/AssetDataWidgetConstructorBase.h"

#include "DynamicAssetDataColumnBaseWidget.generated.h"

// Registers the shared cell + tooltip constructors for the asset-reference tag columns whose only
// per-column specialization is the label (resolved from the column's attribute metadata at runtime).
UCLASS()
class UDynamicAssetDataColumnWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UDynamicAssetDataColumnWidgetFactory() override = default;

	TEDSASSETDATA_API virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Shared base for the dynamic asset-reference column widgets
USTRUCT()
struct FDynamicAssetDataColumnBaseWidgetConstructor : public FAssetDataWidgetConstructorBase
{
	GENERATED_BODY()

public:
	TEDSASSETDATA_API FDynamicAssetDataColumnBaseWidgetConstructor();
	explicit FDynamicAssetDataColumnBaseWidgetConstructor(const UScriptStruct* InTypeInfo);
	~FDynamicAssetDataColumnBaseWidgetConstructor() override = default;

	// Cell: dynamic asset hyperlink preview resolved from the matched string-attribute template.
	TEDSASSETDATA_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

protected:
	// Human-readable column label. Resolved from the matched column's attribute metadata (the label the
	// content browser cached for the tag), falling back to a display string derived from the column identifier.
	virtual FText CreateWidgetDisplayNameText(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::RowHandle Row) const override;
};

// Tooltip variant base: shows the column's raw string value as a plain "Label: Value" row instead of the dynamic asset hyperlink.
USTRUCT()
struct FDynamicAssetDataColumnTooltipWidgetConstructor : public FDynamicAssetDataColumnBaseWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSASSETDATA_API FDynamicAssetDataColumnTooltipWidgetConstructor();
	explicit FDynamicAssetDataColumnTooltipWidgetConstructor(const UScriptStruct* InTypeInfo);
	~FDynamicAssetDataColumnTooltipWidgetConstructor() override = default;

	virtual FName GetStyleName() const override;

	TEDSASSETDATA_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
