// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "EditorDataHierarchyWidget.generated.h"

class SWidget;

UCLASS()
class UEditorDataHierarchyWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UEditorDataHierarchyWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FEditorDataHierarchyWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	FEditorDataHierarchyWidgetConstructor();
	~FEditorDataHierarchyWidgetConstructor() override = default;

	virtual TConstArrayView<const UScriptStruct*> GetAdditionalColumnsList() const override;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
