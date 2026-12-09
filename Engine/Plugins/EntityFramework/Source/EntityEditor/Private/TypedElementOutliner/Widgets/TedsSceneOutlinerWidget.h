// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/SceneOutlinerWidget.h"

#include "TedsSceneOutlinerWidget.generated.h"

namespace UE::Editor::DataStorage
{
	class IHierarchyViewerDataInterface;
	class ICoreProvider;
}

namespace UE::Editor::Outliner
{
	class FTedsOutlinerFilter;
}

UCLASS()
class UEntityEditorSceneOutlinerWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UEntityEditorSceneOutlinerWidgetFactory() override = default;
	
	ENTITYEDITOR_API void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	ENTITYEDITOR_API void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FEntityEditorHybridSceneOutlinerWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FEntityEditorHybridSceneOutlinerWidgetConstructor();
	~FEntityEditorHybridSceneOutlinerWidgetConstructor() override = default;

	ENTITYEDITOR_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

USTRUCT()
struct FEntityEditorTedsSceneOutlinerWidgetConstructor : public FTedsSceneOutlinerWidgetConstructor
{
	GENERATED_BODY()

public:
	FEntityEditorTedsSceneOutlinerWidgetConstructor();

	// Use the Scene Graph outliner cell/header purposes so entity specific widgets (e.g. the label sorter) take priority
	virtual void GetWidgetPurposes(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams) override;
	virtual UE::Editor::DataStorage::FQueryDescription GetQueryDescription() const override;
	// Add Entity/SceneGraph specific filters
	virtual void GetFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TArray<TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const override;
	virtual void GetTypeFilterCategories(TMap<FName, TArray<TSharedPtr<FFilterCategory>>>& OutTypeFilterCategoryMap) const override;
	virtual void GetShowOptionsFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TMap<FName, TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const override;
	// Persist expansion state for entity/prefab rows across reinstancing by parenting per-outliner UI rows under the outliner row in the widget hierarchy
	virtual void GetExpansionStateBridge(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams) override;
	// Let the hide/show observers also see the entity metadata rows, which are admitted without an object
	virtual void GetAdditionalObserverQueries(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams) override;
	// Add Scene Graph specific entries (e.g. Show Entity GUIDs) to the Show section of the settings menu
	virtual void GetInitializeViewMenuExtender(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams) override;
	virtual void PostOutlinerCreated(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle OutlinerRow, const UE::Editor::Outliner::FTedsOutlinerParams& Params) override;
};
