// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "VerseTooltipWidget.generated.h"

UCLASS()
class UVerseTooltipWidgetFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVerseTooltipWidgetFactory() override = default;

	// UEditorDataStorageFactory
	virtual void RegisterWidgetConstructors(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	// ~UEditorDataStorageFactory
};

USTRUCT()
struct FVerseTooltipWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseTooltipWidgetConstructor();
	~FVerseTooltipWidgetConstructor() override = default;

	// FSimpleWidgetConstructor
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	// ~FSimpleWidgetConstructor
};
