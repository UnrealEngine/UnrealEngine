// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TableChunkCountWidget.generated.h"

class SWidget;

/** Shows the number of chunks a table currently tracks, followed by the most it has tracked at once. */
USTRUCT()
struct FTableChunkCountWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FTableChunkCountWidgetConstructor();
	~FTableChunkCountWidgetConstructor() override = default;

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
