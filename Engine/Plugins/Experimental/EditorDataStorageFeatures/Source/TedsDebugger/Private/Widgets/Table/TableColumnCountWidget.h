// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TableColumnCountWidget.generated.h"

class SWidget;

/** Shows the number of columns in a table's composition. */
USTRUCT()
struct FTableColumnCountWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FTableColumnCountWidgetConstructor();
	~FTableColumnCountWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	virtual void SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const override;

private:
	// Wide enough for the header label, as a count never needs more room than that.
	static constexpr float ColumnWidth = 90.0f;
};
