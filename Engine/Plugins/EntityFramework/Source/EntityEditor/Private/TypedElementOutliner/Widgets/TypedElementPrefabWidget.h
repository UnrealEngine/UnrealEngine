// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/TypeInfoWidget.h"

#include "TypedElementPrefabWidget.generated.h"

USTRUCT()
struct FPrefabScratch
{
	GENERATED_BODY()
		
	FString SortKey;
};

/*
 * Widget for the Outliner that shows if the object attached to a row is a Prefab, otherwise shows the Type of the object'
 * (fall back to FTYpedElementTypeInfoWidgetConstructor)
 */
UCLASS()
class UTypedElementPrefabWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTypedElementPrefabWidgetFactory() override = default;

	ENTITYEDITOR_API void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	ENTITYEDITOR_API void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

};

USTRUCT(meta = (DisplayName = "Prefab Widget"))
struct FTypedElementPrefabWidgetTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT()
struct FTypedElementPrefabWidgetConstructor : public FTypeInfoWidgetConstructor
{
	GENERATED_BODY()

public:
	FTypedElementPrefabWidgetConstructor();
	~FTypedElementPrefabWidgetConstructor() override = default;

	virtual TConstArrayView<const UScriptStruct*> GetAdditionalColumnsList() const override;
	
	static void OnPrefabColumnAddedToRow(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		TWeakPtr<UE::Editor::DataStorage::ITedsWidget> TedsWidget, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow);

protected:
	static TSharedRef<SWidget> CreatePrefabHyperlinkWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow);
	
	ENTITYEDITOR_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	ENTITYEDITOR_API virtual FText CreateWidgetDisplayNameText(
		UE::Editor::DataStorage::ICoreProvider* DataStorage, 
		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle) const override;

	ENTITYEDITOR_API virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

};
