// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/Text/TextLayout.h"
#include "Internationalization/Text.h"

#include "CounterWidget.generated.h"

#define UE_API TEDSUI_API

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class IUiProvider;
} // namespace UE::Editor::DataStorage

class SWindow;
class UScriptStruct;

UCLASS(MinimalAPI)
class UCounterWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	static UE_API UE::Editor::DataStorage::IUiProvider::FPurposeID LevelEditorWidgetPurpose;

	UE_API UCounterWidgetFactory();
	~UCounterWidgetFactory() override = default;

	UE_API void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	UE_API void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	UE_API void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	static UE_API void EnableCounterWidgets();

private:
	static UE_API void SetupMainWindowIntegrations(TSharedPtr<SWindow> ParentWindow, bool bIsRunningStartupDialog);

	static UE_API bool bAreCounterWidgetsEnabled;
	static UE_API bool bHasBeenSetup;
};

/**
 * Constructor for the counter widget. The counter widget accepts a "count"-query. The query will be periodically
 * run and the result is written to a textbox widget after it's been formatted using LabelText. An example for 
 * LabelText is "{0} {0}|plural(one=MyCounter, other=MyCounters)" which will use "MyCounter" if there's exactly one
 * entry found and otherwise "MyCounters".
 */
USTRUCT()
struct FCounterWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	UE_API FCounterWidgetConstructor();
	~FCounterWidgetConstructor() override = default;

	UE_API TConstArrayView<const UScriptStruct*> GetAdditionalColumnsList() const override;

	FText ToolTipText{ NSLOCTEXT("TypedElementUI_CounterWidget", "Tooltip", "Shows the total number found in the editor.") };
	FText LabelText{ NSLOCTEXT("TypedElementUI_CounterWidget", "Label", "Counted") };
	UE::Editor::DataStorage::QueryHandle Query;

protected:
	UE_API TSharedPtr<SWidget> CreateWidget(const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	UE_API bool SetColumns(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle Row) override;
};

USTRUCT(meta = (DisplayName = "Counter widget"))
struct FCounterWidgetColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FTextFormat LabelTextFormatter;
	UE::Editor::DataStorage::QueryHandle Query;
};

#undef UE_API
