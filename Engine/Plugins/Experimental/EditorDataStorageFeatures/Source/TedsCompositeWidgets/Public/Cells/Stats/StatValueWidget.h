// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "StatValueWidget.generated.h"

class SWidget;

/**
 * Shows the value a statistic carries by matching the columns on its row against the cell widgets registered for them.
 * Renders nothing itself. Which column carries the value differs per statistic, so a new kind of value only needs a widget
 * for its own column.
 *
 * Registered under its own purpose, as the column it presents is only known per row. Find it through GetPurposeID().
 */
USTRUCT()
struct FStatValueWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	/** Purpose this widget is registered under. */
	TEDSCOMPOSITEWIDGETS_API static UE::Editor::DataStorage::IUiProvider::FPurposeID GetPurposeID();
	/** Everything the purpose is registered with. */
	TEDSCOMPOSITEWIDGETS_API static UE::Editor::DataStorage::IUiProvider::FPurposeInfo GetPurposeInfo();

	FStatValueWidgetConstructor();
	~FStatValueWidgetConstructor() override = default;

	/** Named after what it shows, as it declares no column to be named after. */
	virtual FText CreateWidgetDisplayNameText(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::RowHandle Row) const override;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
