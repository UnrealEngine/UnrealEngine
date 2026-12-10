// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TableNameWidget.generated.h"

class SWidget;

/** Shows a table's name behind an icon for the kind of table it is, so the two do not each cost a column. */
USTRUCT()
struct FTableNameWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FTableNameWidgetConstructor();
	~FTableNameWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	virtual void SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const override;

private:
	static constexpr float IconToNameSpacing = 4.0f;
	// Table names are the longest text in the list, so they get a larger share of the room the fixed columns leave.
	static constexpr float ColumnFill = 2.0f;
};

/**
 * Header for the combined name column. Without one the header takes the name of the first matched column by struct name, which
 * is the type column rather than anything describing the pair.
 */
USTRUCT()
struct FTableNameHeaderWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FTableNameHeaderWidgetConstructor();
	~FTableNameHeaderWidgetConstructor() override = default;

protected:
	virtual TSharedPtr<SWidget> CreateWidget(const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
