// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "VerseEntityPropertyWidget.generated.h"

// Widget factory that registers the cell and value picker below for property rows tagged with FVerseEntityPropertyTag.
UCLASS()
class UVerseEntityPropertyWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVerseEntityPropertyWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Property editor cell for verse::entity (or subclass) properties: a combo button showing the current value, whose menu is the entity value picker.
// Also accepts compatible assets dropped onto it.
USTRUCT()
struct FVerseEntityPropertyWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseEntityPropertyWidgetConstructor();
	~FVerseEntityPropertyWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

// Value picker for verse::entity (or subclass) properties. The "Reference" context lists existing objects contained by the current scope's
// root entity.
USTRUCT()
struct FVerseEntityValuePickerConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseEntityValuePickerConstructor();
	~FVerseEntityValuePickerConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
