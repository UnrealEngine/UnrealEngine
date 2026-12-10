// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TableChunkConfigWidget.generated.h"

class SWidget;

/** Shows how a table divides its storage, as the size of a chunk and the number of rows that fit in one. */
USTRUCT()
struct FTableChunkConfigWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FTableChunkConfigWidgetConstructor();
	~FTableChunkConfigWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	virtual void SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const override;

private:
	// The chunk size and row count are short, so the room is better left to the columns that fill.
	static constexpr float ColumnWidth = 110.0f;
};
