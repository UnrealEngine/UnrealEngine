// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "VerseClassValuePropertyWidget.generated.h"

// Widget factory that registers the cell and value picker below for Verse subtype properties, which hold a class rather than an object.
UCLASS()
class UVerseClassValuePropertyWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVerseClassValuePropertyWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Property editor cell for Verse subtype properties: a combo button showing the current class, whose menu is the Verse class value picker.
USTRUCT()
struct FVerseClassValuePropertyWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseClassValuePropertyWidgetConstructor();
	~FVerseClassValuePropertyWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

// Value picker for Verse subtype properties, also used by the optional property widget to set an optional of one. It lists the classes the
// property accepts that the Verse access specifiers let the editing scope name.
USTRUCT()
struct FVerseClassValuePickerWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseClassValuePickerWidgetConstructor();
	~FVerseClassValuePickerWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
