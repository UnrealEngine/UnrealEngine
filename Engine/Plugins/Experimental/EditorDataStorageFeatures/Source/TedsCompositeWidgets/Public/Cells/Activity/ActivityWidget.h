// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "ActivityWidget.generated.h"

class SWidget;

/**
 * Shows the description of a piece of ongoing work, followed by its progress if the activity row has a progress column.
 *
 * Registered under its own purpose, so tools showing rows from the activity tables can find it through GetPurposeID().
 */
USTRUCT()
struct FActivityWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	/** Purpose this widget is registered under. */
	TEDSCOMPOSITEWIDGETS_API static UE::Editor::DataStorage::IUiProvider::FPurposeID GetPurposeID();
	/** Everything the purpose is registered with. */
	TEDSCOMPOSITEWIDGETS_API static UE::Editor::DataStorage::IUiProvider::FPurposeInfo GetPurposeInfo();

	FActivityWidgetConstructor();
	~FActivityWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
