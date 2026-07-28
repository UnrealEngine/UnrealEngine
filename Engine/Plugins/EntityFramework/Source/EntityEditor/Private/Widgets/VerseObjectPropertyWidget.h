// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "VerseObjectPropertyWidget.generated.h"

// Widget factory to construct a widget to display for verse object properties in the property editor
UCLASS()
class UVerseObjectPropertyWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVerseObjectPropertyWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Widget that displays an everything picker for verse object properties. Split into two separate widgets for generic verse properties vs entity
// ref properties on construction since those cannot be differentiated by columns/tags at the TEDS UI matching level yet.
USTRUCT()
struct FVerseObjectPropertyWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseObjectPropertyWidgetConstructor();
	~FVerseObjectPropertyWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};