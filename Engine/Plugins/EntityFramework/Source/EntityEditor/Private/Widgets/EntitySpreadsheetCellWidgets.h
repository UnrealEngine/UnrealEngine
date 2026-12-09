// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/OutlinerCDOTextWidget.h"
#include "Widgets/OutlinerEntityTextWidget.h"

#include "EntitySpreadsheetCellWidgets.generated.h"

// Puts the outliner's entity widgets on the spreadsheet's cell purpose
UCLASS()
class UEntitySpreadsheetCellWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UEntitySpreadsheetCellWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FSpreadsheetEntityTextWidgetConstructor : public FOutlinerEntityTextWidgetConstructor
#if CPP
	, public FOutlinerCDOTextWidgetConstructor
#endif
{
	GENERATED_BODY()

	FSpreadsheetEntityTextWidgetConstructor();

protected:
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
