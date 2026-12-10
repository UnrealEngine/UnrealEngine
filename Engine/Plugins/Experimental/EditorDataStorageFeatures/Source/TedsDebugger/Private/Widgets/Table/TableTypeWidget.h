// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Columns/TableColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TableTypeWidget.generated.h"

struct FSlateBrush;
class SWidget;

namespace UE::Editor::DataStorage::Debug
{
	/** The registered type brushes are 16x16, so anything larger only scales the icon up. */
	inline constexpr float TableTypeIconSize = 16.0f;

	/** Icon standing in for a table type where there is no room to write the type out. */
	const FSlateBrush* GetTableTypeIcon(EEditorDataStorageTableType Type);

	/** Display name of a table type. */
	FText GetTableTypeText(EEditorDataStorageTableType Type);
} // namespace UE::Editor::DataStorage::Debug

/** Shows the kind of table a row describes as an icon. */
USTRUCT()
struct FTableTypeWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FTableTypeWidgetConstructor();
	~FTableTypeWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

/** Header for the table type column, which is too narrow for a readable text label. */
USTRUCT()
struct FTableTypeHeaderWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FTableTypeHeaderWidgetConstructor();
	~FTableTypeHeaderWidgetConstructor() override = default;

protected:
	virtual TSharedPtr<SWidget> CreateWidget(const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	virtual bool FinalizeWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle Row, const TSharedPtr<SWidget>& Widget) override;

private:
	// Without a fixed width the column claims a share of the header row far beyond what a single icon needs.
	static constexpr float ColumnWidth = 24.0f;
};
