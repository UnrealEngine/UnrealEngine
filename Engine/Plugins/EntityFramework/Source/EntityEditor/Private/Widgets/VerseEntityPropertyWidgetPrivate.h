// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseObjectPropertyWidgetBase.h"

class FEditorModeTools;

// Property editor cell for verse::entity (or subclass) properties. Entities reference other objects in the scene and support asset drag/drop.
class SVerseEntityPropertyWidget : public SVerseObjectCellBase
{
public:
	SLATE_BEGIN_ARGS(SVerseEntityPropertyWidget) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

protected:
	void ConstructEntityCell(UE::Editor::DataStorage::ICoreProvider* InDataStorage, UE::Editor::DataStorage::RowHandle InTargetRow,
		UE::Editor::DataStorage::RowHandle InWidgetRow);
};

// Picker for verse::entity (or subclass) values: the "Reference" view lists existing objects contained by the current scope's root entity.
class SVerseEntityValuePicker : public SVerseObjectPickerBase
{
public:
	SLATE_BEGIN_ARGS(SVerseEntityValuePicker) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

protected:
	void ConstructEntityPicker(UE::Editor::DataStorage::ICoreProvider* InDataStorage, UE::Editor::DataStorage::RowHandle InTargetRow,
		UE::Editor::DataStorage::RowHandle InWidgetRow);

	virtual TSharedRef<SWidget> MakeReferenceContextView() override;

	TWeakPtr<FEditorModeTools> GetPickerModeTools() const;
};
