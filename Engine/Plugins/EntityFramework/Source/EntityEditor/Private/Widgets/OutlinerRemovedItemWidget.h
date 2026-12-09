// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/OutlinerIconWidget.h"
#include "Widgets/OutlinerTextWidget.h"

#include "OutlinerRemovedItemWidget.generated.h"

// Widget factory for ghost rows representing entities or components removed from a prefab instance.
// Registers both the label text widget (italic + subdued color, matching the subobject editor's removed-component styling)
// and the override-removed icon badge.
UCLASS()
class UOutlinerRemovedItemWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FOutlinerRemovedItemTextWidgetConstructor : public FOutlinerTextWidgetConstructor
{
	GENERATED_BODY()

public:
	FOutlinerRemovedItemTextWidgetConstructor();

	// Force the non-editable path. The widget factory matches only on FPrefabRemoved* columns, so every row this constructor sees is
	// a non-interactive ghost — bypass the parent's IsEditable metadata dispatch which would otherwise route to CreateEditableWidget
	// (the prefab editor registers FTypedElementLabelColumn as IsMutable).
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

protected:
	virtual TSharedPtr<SWidget> CreateNonEditableWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

// Icon constructor for ghost rows. Always returns the "override removed" brushes; the tooltip text adapts based on whether the row carries the entity- or component-removed column.
USTRUCT()
struct FOutlinerRemovedItemIconWidgetConstructor : public FOutlinerIconWidgetConstructor
{
	GENERATED_BODY()

public:
	FOutlinerRemovedItemIconWidgetConstructor(const UScriptStruct* InTypeInfo = StaticStruct());

protected:
	virtual const FOutlinerIconWidgetLogic& GetLogic() const override;
};
