// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#include "SceneOutlinerWidget.generated.h"

#define UE_API TEDSOUTLINER_API

class FExtender;
class FMenuBuilder;
struct FSceneOutlinerInitializationOptions;

namespace UE::Editor::Outliner
{
	class FTedsSceneOutlinerWorldFilter;
	class ITedsOutlinerHierarchyDataInterface;
	class FTedsOutlinerFilter;
	struct FTedsOutlinerColumnDescription;
	struct FTedsOutlinerParams;
}

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

class UTypedElementSelectionSet;

UCLASS()
class UTedsOutlinerWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTedsOutlinerWidgetFactory() override = default;
	
	UE_API void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	UE_API void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FTedsSceneOutlinerWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSOUTLINER_API FTedsSceneOutlinerWidgetConstructor();
	~FTedsSceneOutlinerWidgetConstructor() override = default;

	/**
	 * Constructs the Outliner Widget. If overridden, ensure that the resulting SSceneOutliner is
	 * referenced in an added FSceneOutlinerColumn on the WidgetRow and the TabIdentifier is gotten via metadata
	 */
	TEDSOUTLINER_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	/** Adds parameters to the default (non-TEDS) SceneOutlinerInitializationOptions used to create the SSceneOutliner */
	TEDSOUTLINER_API virtual void GetSceneOutlinerInitializationOptions(FName TabIdentifier, FSceneOutlinerInitializationOptions& InitOptions);
	/** Gets the query description that will be used to populate rows in this Teds Outliner */
	TEDSOUTLINER_API virtual UE::Editor::DataStorage::FQueryDescription GetQueryDescription() const;
	/** Gets the columns to display in this Teds Outliner and any additional metadata */
	TEDSOUTLINER_API virtual UE::Editor::Outliner::FTedsOutlinerColumnDescription GetColumnDescription() const;
	/** Adds FTedsOutlinerFilters to an array used to populate the Outliner FilterBar */
	TEDSOUTLINER_API virtual void GetFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		TArray<TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const;
	/** Adds FTedsOutlinerFilters to an array used to populate the Outliner Show Options */
	TEDSOUTLINER_API virtual void GetShowOptionsFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		TMap<FName, TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const;
	TEDSOUTLINER_API virtual void GetInitializeViewMenuExtender(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams);
	/** Binds the delegate called before default double-click behavior */
	TEDSOUTLINER_API virtual void GetOnItemDoubleClick(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams);
	/** Whether we should add the Row Handle column to the Outliner, by default this is controlled by a CVar */
	TEDSOUTLINER_API virtual bool ShowRowHandleColumn() const;
	/** Whether Parent rows should be force added back when filtered or searched out */
	TEDSOUTLINER_API virtual bool ForceShowParents() const;
	/** Whether the Teds Outliner will create observers to track addition/removal of rows and update */
	TEDSOUTLINER_API virtual bool UseDefaultObservers() const;
	/** Whether the Teds Outliner will create a view button (settings cog) pre-populated with hierarchy actions */
	TEDSOUTLINER_API virtual bool ShowViewButton() const;
	/** Gets the defined hierarchy to show, if nullptr, a flat list will be presented */
	TEDSOUTLINER_API virtual TSharedPtr<UE::Editor::Outliner::ITedsOutlinerHierarchyDataInterface> GetHierarchyData(UE::Editor::DataStorage::ICoreProvider* DataStorage) const;
	/** Gets the selection set to use for this Outliner, if nullptr it doesn't propagate tree selection through TypedElementSelectionInterface */
	TEDSOUTLINER_API virtual UTypedElementSelectionSet* GetSelectionSet() const;
	/** Gets a conversion map to map legacy Outliner filters to TEDS Filters, if a filter is not mapped, it will not appear in the add filter menu */
	TEDSOUTLINER_API virtual TMap<FName, TVariant<UE::Editor::DataStorage::QueryHandle, UE::Editor::DataStorage::Queries::TConstQueryFunction<bool>>>
		GetLegacyFilterConversionMap(UE::Editor::DataStorage::ICoreProvider* DataStorage) const;
	
protected:
	/** Gets the FSceneOutlinerInitializationOptions defined in the Level Editor for the Scene Outliner to be used as the default */
	TEDSOUTLINER_API void GetLevelEditorSceneOutlinerInitOptions(FName TabIdentifier, FSceneOutlinerInitializationOptions& OutInitOptions) const;
	
private:
	void AddFavoriteFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TArray<TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const;

	// Store the World filter so it can be referenced by the World Picker post-creation
	TSharedPtr<UE::Editor::Outliner::FTedsSceneOutlinerWorldFilter> WorldFilter;
};

#undef UE_API
