// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Internationalization/Text.h"
#include "UObject/ObjectMacros.h"

#include "ContentBrowserListViewNameWidget.generated.h"

class IEditorDataStorageProvider;
class UScriptStruct;

UCLASS()
class UContentBrowserListViewNameWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	static FName WidgetPurpose;

	~UContentBrowserListViewNameWidgetFactory() override = default;

	TEDSASSETDATA_API virtual void RegisterWidgetPurposes(IEditorDataStorageUiProvider& DataStorageUi) const override;

	TEDSASSETDATA_API void RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage,
		IEditorDataStorageUiProvider& DataStorageUi) const override;
};

// Content Browser Label + Thumbnail widget
USTRUCT()
struct FContentBrowserListViewNameWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSASSETDATA_API FContentBrowserListViewNameWidgetConstructor();
	TEDSASSETDATA_API explicit FContentBrowserListViewNameWidgetConstructor(const UScriptStruct* TypeInfo);
	~FContentBrowserListViewNameWidgetConstructor() override = default;

	TEDSASSETDATA_API virtual TSharedPtr<SWidget> CreateWidget(
		IEditorDataStorageProvider* DataStorage,
		IEditorDataStorageUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow, 
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

private:
	TArray<TWeakObjectPtr<const UScriptStruct>> GetThumbnailColumns();
	TArray<TWeakObjectPtr<const UScriptStruct>> GetLabelColumns();
};
