// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "DynamicAssetDataColumnBaseWidget.generated.h"

class IEditorDataStorageProvider;

UCLASS()
class UDynamicAssetDataColumnBaseWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UDynamicAssetDataColumnBaseWidgetFactory() override = default;

	TEDSASSETDATA_API void RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage,
		IEditorDataStorageUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FDynamicAssetDataColumnBaseWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSASSETDATA_API FDynamicAssetDataColumnBaseWidgetConstructor();
	~FDynamicAssetDataColumnBaseWidgetConstructor() override = default;

	TEDSASSETDATA_API virtual TSharedPtr<SWidget> CreateWidget(
		IEditorDataStorageProvider* DataStorage,
		IEditorDataStorageUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
