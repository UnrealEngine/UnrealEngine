// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TableRowCountWidget.generated.h"

class SWidget;

/** Shows the number of rows a table currently holds, followed by the most it has held at once. */
USTRUCT()
struct FTableRowCountWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FTableRowCountWidgetConstructor();
	~FTableRowCountWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	virtual void SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const override;

private:
	// Wide enough for two eight digit counts with their group separators.
	static constexpr float ColumnWidth = 150.0f;
};
