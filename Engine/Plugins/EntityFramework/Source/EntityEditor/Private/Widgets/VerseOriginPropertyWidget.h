// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "VerseOriginPropertyWidget.generated.h"

// Widget factory that registers the cell and value picker below for property rows tagged with FVerseOriginPropertyTag.
UCLASS()
class UVerseOriginPropertyWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVerseOriginPropertyWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Property editor cell for origin properties: the entity cell, showing the entity the origin refers to. An entity isn't an origin itself, so a
// picked or dropped entity is written wrapped in a new entity_origin.
USTRUCT()
struct FVerseOriginPropertyWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseOriginPropertyWidgetConstructor();
	~FVerseOriginPropertyWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

// Value picker for origin properties: the entity picker, minus entities that would create a circular origin dependency. The picked entity is
// written wrapped in a new entity_origin.
USTRUCT()
struct FVerseOriginValuePickerConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseOriginValuePickerConstructor();
	~FVerseOriginValuePickerConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
