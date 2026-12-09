// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "VerseComponentPropertyWidget.generated.h"

// Widget factory that registers the cell and value picker below for property rows tagged with FVerseComponentPropertyTag.
UCLASS()
class UVerseComponentPropertyWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVerseComponentPropertyWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Property editor cell for verse::component (or subclass) properties: a combo button showing the current value, whose menu is the component value
// picker.
USTRUCT()
struct FVerseComponentPropertyWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseComponentPropertyWidgetConstructor();
	~FVerseComponentPropertyWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

// Value picker for verse::component (or subclass) properties. A component can't exist without the entity it's added to, so it's only referenced:
// the picker lists the existing components contained by the current scope's root entity and has no context to create one.
USTRUCT()
struct FVerseComponentValuePickerConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseComponentValuePickerConstructor();
	~FVerseComponentValuePickerConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
