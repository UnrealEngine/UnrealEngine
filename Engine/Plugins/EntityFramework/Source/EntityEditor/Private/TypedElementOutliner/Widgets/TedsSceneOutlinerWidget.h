// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/SceneOutlinerWidget.h"
#include "Widgets/OutlinerLabelWidget.h"

#include "TedsSceneOutlinerWidget.generated.h"

namespace UE::Editor::DataStorage
{
	class IHierarchyViewerDataInterface;
	class ICoreProvider;

	class FEntityEditorTedsSceneOutlinerLabelWidgetSorter final : public FOutlinerLabelWidgetSorter
	{
	public:
		virtual FText GetShortName() const override;
		virtual FName GetIdentifier() const override;

	protected:
		/** Same key as the base builds, except an entity's label has its GUID stripped first. */
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row, const FTypedElementLabelColumn* Column,
			FOutlinerLabelSortScratch& OutScratch) const override;
	};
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

	virtual UE::Editor::DataStorage::FQueryDescription GetQueryDescription() const;
	// Add Entity/SceneGraph specific filters
	virtual void GetFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TArray<TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const override;
	virtual void GetShowOptionsFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TMap<FName, TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const override;
	// Persist expansion state for entity/prefab rows across reinstancing by parenting per-outliner UI rows under the outliner row in the widget hierarchy
	virtual void GetExpansionStateBridge(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams) override;
};

USTRUCT()
struct FEntityEditorTedsSceneOutlinerLabelHeaderConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()
public:
	FEntityEditorTedsSceneOutlinerLabelHeaderConstructor();
	~FEntityEditorTedsSceneOutlinerLabelHeaderConstructor() override = default;
	ENTITYEDITOR_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	ENTITYEDITOR_API virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
