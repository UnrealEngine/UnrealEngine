// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "UrlWidget.generated.h"

class IEditorDataStorageProvider;
class IEditorDataStorageUiProvider;
class UScriptStruct;

UCLASS()
class UUrlWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UUrlWidgetFactory() override = default;

	void RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage,
		IEditorDataStorageUiProvider& DataStorageUi) const override;
};

// Widget to display a URL in TEDS
USTRUCT()
struct FUrlWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FUrlWidgetConstructor();
	~FUrlWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		IEditorDataStorageProvider* DataStorage,
		IEditorDataStorageUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow, 
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};