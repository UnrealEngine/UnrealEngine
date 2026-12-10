// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "VerseDetailsWidget.generated.h"

UCLASS()
class UVerseDetailsWidgetFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVerseDetailsWidgetFactory() override = default;

	// UEditorDataStorageFactory
	virtual void RegisterWidgetConstructors(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	// ~UEditorDataStorageFactory
};

/** The details panel of a Verse path row: its name and Verse type, the thumbnail of its asset, its Verse data, then the engine data of its asset */
USTRUCT()
struct FVerseItemDetailsWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseItemDetailsWidgetConstructor();
	~FVerseItemDetailsWidgetConstructor() override = default;

	// FSimpleWidgetConstructor
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	// ~FSimpleWidgetConstructor
};
