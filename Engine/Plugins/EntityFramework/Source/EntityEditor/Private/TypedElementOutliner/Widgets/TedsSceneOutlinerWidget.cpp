// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsSceneOutlinerWidget.h"

#include "Columns/EntityEditorWidgetColumns.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Columns/SceneOutlinerColumns.h"
#include "Columns/VerseAccessSpecifierColumns.h"
#include "Compatibility/SceneOutlinerRowHandleColumn.h"
#include "Containers/Ticker.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScopeTypes.h"
#include "Entity.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "OutlinerEntityLabelWidget.h"
#include "TedsActorTableNames.h"
#include "ILevelEditor.h"
#include "ISceneOutliner.h"
#include "IVerseAccessSpecifierProvider.h"
#include "LevelEditor.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "MetaDataOutliner/EntityMetaDataOutlinerIntegration.h"
#include "Modules/ModuleManager.h"
#include "SceneGraphEditorSettings.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneOutlinerModule.h"
#include "SSceneOutliner.h"
#include "TedsOutlinerHelpers.h"
#include "TedsOutlinerImpl.h"
#include "TedsOutlinerModule.h"
#include "TedsOutlinerFilter.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "TypedElementOutliner/TedsHybridOutlinerHelpers.h"
#include "TypedElementOutliner/ActorCompatibility/TEDSActorOutlinerMode.h"

#define LOCTEXT_NAMESPACE "TedsEntityEditorSceneOutlinerWidget"

namespace UE::EntityEditor::Private
{
	static const FName SceneGraphOutlinerPurposeNamespace = "SceneGraphOutliner";

	UE::Editor::DataStorage::RowHandle LookupOutlinerRow(const UE::Editor::DataStorage::ICoreProvider* Storage, const FName OutlinerId)
	{
		using namespace UE::Editor::DataStorage;
		if (!Storage || OutlinerId.IsNone())
		{
			return InvalidRowHandle;
		}
		return Storage->LookupMappedRow(UE::Editor::Outliner::OutlinerMappingDomain, FMapKey(OutlinerId));
	}

	/**
	 * Hides entity and component rows the current editing scope can't read. Whether access specifiers are enforced is scope
	 * data rather than data on these rows, so TEDS won't re-filter them on its own; the outliner is refreshed whenever the
	 * FVerseAccessSpecifierEnforcementColumn on the root scope changes.
	 */
	class FHideVerseInaccessibleRowsFilter : public UE::Editor::Outliner::FTedsOutlinerFilter
	{
	public:
		FHideVerseInaccessibleRowsFilter(UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::Queries::TConstQueryFunction<bool>&& InFilterQuery)
			: FTedsOutlinerFilter(FName(TEXT("HideVerseInaccessibleRows")), FText::GetEmpty(), MoveTemp(InFilterQuery),
				/*bInteractiveFilter=*/ false, /*bActiveByDefault=*/ true)
			, Storage(InStorage)
		{
		}

		virtual ~FHideVerseInaccessibleRowsFilter() override
		{
			StopWatchingAccessEnforcement();
		}

		virtual void ActiveStateChanged(bool bActive) override
		{
			FTedsOutlinerFilter::ActiveStateChanged(bActive);
			if (bActive)
			{
				StartWatchingAccessEnforcement();
			}
			else
			{
				StopWatchingAccessEnforcement();
			}
		}

	private:
		UE::Editor::DataStorage::Scope::FScopeDataVersion GetAccessEnforcementVersion() const
		{
			return Storage.GetScopeDataVersion<FVerseAccessSpecifierEnforcementColumn>(Storage.GetRootScope());
		}

		bool IsAccessEnforced() const
		{
			return UE::EntityEditor::AccessSpecifier::AreAccessSpecifiersEnforced(Storage, Storage.GetRootScope());
		}

		void StartWatchingAccessEnforcement()
		{
			if (AccessEnforcementTickerHandle.IsValid())
			{
				return;
			}
			LastAccessEnforcementVersion = GetAccessEnforcementVersion();
			bLastAccessEnforced = IsAccessEnforced();
			// Filters aren't shared-from-this, so the ticker is bound raw and removed before the filter is destroyed
			AccessEnforcementTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FHideVerseInaccessibleRowsFilter::RefreshIfAccessEnforcementChanged));
		}

		void StopWatchingAccessEnforcement()
		{
			FTSTicker::RemoveTicker(AccessEnforcementTickerHandle);
			AccessEnforcementTickerHandle.Reset();
		}

		bool RefreshIfAccessEnforcementChanged(float DeltaTime)
		{
			const UE::Editor::DataStorage::Scope::FScopeDataVersion AccessEnforcementVersion = GetAccessEnforcementVersion();
			if (AccessEnforcementVersion != LastAccessEnforcementVersion)
			{
				LastAccessEnforcementVersion = AccessEnforcementVersion;
				// The version moves on any scope data write to the root scope, so only refresh when the value flips
				const bool bAccessEnforced = IsAccessEnforced();
				if (bAccessEnforced != bLastAccessEnforced)
				{
					bLastAccessEnforced = bAccessEnforced;
					if (const TSharedPtr<UE::Editor::Outliner::FTedsOutlinerImpl> TedsOutlinerImplPin = TedsOutlinerImpl.Pin())
					{
						TedsOutlinerImplPin->FullRefresh();
					}
				}
			}
			return true;
		}

		UE::Editor::DataStorage::ICoreProvider& Storage;
		UE::Editor::DataStorage::Scope::FScopeDataVersion LastAccessEnforcementVersion;
		bool bLastAccessEnforced = false;
		FTSTicker::FDelegateHandle AccessEnforcementTickerHandle;
	};
}

void UEntityEditorSceneOutlinerWidgetFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;

	const IUiProvider::FPurposeInfo HybridOutlinerPurpose = IUiProvider::FPurposeInfo(
		"LevelEditor", "SceneOutliner", "HybridOutliner",
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("HybridOutlinerPurpose", "Widget used to generate the TEDS Hybrid ISceneOutliner widget."),
		IUiProvider::FPurposeInfo("LevelEditor", "SceneOutliner", "ActorOutliner").GeneratePurposeID());

	const IUiProvider::FPurposeInfo TedsSGOutlinerPurpose = IUiProvider::FPurposeInfo(
		"LevelEditor", "SceneOutliner", "TedsSGOutliner",
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("TedsSGOutlinerPurpose", "Widget used to generate the TEDS ISceneOutliner widget for Scene Graph."),
		IUiProvider::FPurposeInfo("LevelEditor", "SceneOutliner", "TedsOutliner").GeneratePurposeID());

	DataStorageUi.RegisterWidgetPurpose(HybridOutlinerPurpose);
	DataStorageUi.RegisterWidgetPurpose(TedsSGOutlinerPurpose);

	DataStorageUi.RegisterWidgetPurpose(
		IUiProvider::FPurposeInfo(UE::EntityEditor::Private::SceneGraphOutlinerPurposeNamespace, "Cell", NAME_None,
			IUiProvider::EPurposeType::UniqueByNameAndColumn,
			LOCTEXT("SceneGraphOutlinerCellPurpose", "Widgets for cells in any Scene Graph outliner for specific columns or column combinations."),
			IUiProvider::FPurposeInfo("SceneOutliner", "Cell", NAME_None).GeneratePurposeID()));

	DataStorageUi.RegisterWidgetPurpose(
		IUiProvider::FPurposeInfo(UE::EntityEditor::Private::SceneGraphOutlinerPurposeNamespace, "Header", NAME_None,
			IUiProvider::EPurposeType::UniqueByNameAndColumn,
			LOCTEXT("SceneGraphOutlinerHeaderPurpose", "Widgets for headers in any Scene Graph outliner for specific columns or column combinations."),
			IUiProvider::FPurposeInfo("SceneOutliner", "Header", NAME_None).GeneratePurposeID()));
}

void UEntityEditorSceneOutlinerWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorageUi.RegisterWidgetFactory<FEntityEditorHybridSceneOutlinerWidgetConstructor>(DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo(
		"LevelEditor", "SceneOutliner", "HybridOutliner").GeneratePurposeID()));

	DataStorageUi.RegisterWidgetFactory<FEntityEditorTedsSceneOutlinerWidgetConstructor>(DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo(
		"LevelEditor", "SceneOutliner", "TedsSGOutliner").GeneratePurposeID()));

	DataStorageUi.RegisterWidgetFactory<FOutlinerEntityLabelHeaderConstructor>(DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo(
		UE::EntityEditor::Private::SceneGraphOutlinerPurposeNamespace, "Header", NAME_None).GeneratePurposeID()),
		TColumn<FTypedElementLabelColumn>());
}

FEntityEditorHybridSceneOutlinerWidgetConstructor::FEntityEditorHybridSceneOutlinerWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FEntityEditorHybridSceneOutlinerWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::Outliner;

	FSceneOutlinerModule& SceneOutlinerModule = FModuleManager::LoadModuleChecked<FSceneOutlinerModule>("SceneOutliner");
	TWeakPtr<ILevelEditor> LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor")).GetLevelEditorInstance();

	FSceneOutlinerInitializationOptions InitOptions;
	if (TSharedPtr<ILevelEditor> LevelEditorPinned = LevelEditor.Pin())
	{
		// Fallback to the main SceneOutliner Tab Id
		FName TabIdentifier = LevelEditorTabIds::LevelEditorSceneOutliner;
		
		const FMetaDataEntryView OutlinerIdMeta = Arguments.FindGeneric("OutlinerIdentifier");
		if(const FString* const* IdMetaData = OutlinerIdMeta.TryGetExact<const FString*>())
		{
			TabIdentifier = FName(**IdMetaData);
		}
		LevelEditorPinned->GetSceneOutlinerInitializationOptions(TabIdentifier, InitOptions);
	}
	
	FTEDSActorOutlinerModeParams DefaultParams(nullptr);

	// This query is no longer strictly necessary; placeholders for entities and components now inherit from
	// verse::entity and verse::component respectively so they should present as those in the scene outliner.
	// However, there needs to be _some_ query here to avoid pulling all rows into the hybrid outliner.
	DefaultParams.QueryDescription =
		Select()
		.Where()
			.All<FTypedElementPropertyBagPlaceholderTag>()
			.Any<FEntityTag, FEntityComponentTag>()
		.Compile();

	if (TEDSOutliner::Helpers::ShowRowHandlesColumn())
	{
		InitOptions.ColumnMap.Add(FSceneOutlinerRowHandleColumn::GetID(),
		FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 2,
			FCreateSceneOutlinerColumn::CreateLambda([](ISceneOutliner& InSceneOutliner)
			{
				return MakeShareable(new FSceneOutlinerRowHandleColumn(InSceneOutliner,
					FSceneOutlinerRowHandleColumn::FGetRowHandle::CreateStatic(&TEDSOutliner::Helpers::GetRowHandleFromOutlinerItem)));
			})));
	}

	FTedsOutlinerModule& TedsOutlinerModule = FModuleManager::GetModuleChecked<FTedsOutlinerModule>("TedsOutliner");
	UE::Editor::Outliner::FTedsOutlinerColumnDescription ColumnDescription = TedsOutlinerModule.GetLevelEditorTedsOutlinerColumnDescription();
	
	InitOptions.ModeFactory = FCreateSceneOutlinerMode::CreateLambda([DefaultParams, ColumnDescription](SSceneOutliner* Outliner)
	{
		FTEDSActorOutlinerModeParams Params = DefaultParams;
		Params.SceneOutliner = Outliner;
		Params.ColumnDescription = ColumnDescription;
		const FLevelEditorModule* const LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
		if (LevelEditorModule)
		{
			if (auto LevelEditor = LevelEditorModule->GetLevelEditorInstance().Pin())
			{
				Params.SelectionSet = LevelEditor->GetMutableElementSelectionSet();
			}
		}
		return new FTEDSActorOutlinerMode(Params);
	});
	
	// Add the ActorBrowser columns so we have the exact same columns as the level editor Outliner
	SceneOutlinerModule.CreateActorBrowserColumns(InitOptions);
	
	TSharedRef<ISceneOutliner> TEDSActorOutliner = SceneOutlinerModule.CreateSceneOutliner(InitOptions);
	
	UE::Editor::Outliner::Helpers::RegisterOutlinerDealiaser(DataStorage, TEDSActorOutliner, FTreeItemIDDealiaser::CreateStatic(&TEDSOutliner::Helpers::TEDSOutlinerDealiaser));
	TEDSOutliner::Helpers::RegisterOutlinerFilters(TEDSActorOutliner);

	DataStorage->AddColumn(WidgetRow, FSceneOutlinerColumn { .Outliner = TEDSActorOutliner });
	
	return TEDSActorOutliner;
}

FEntityEditorTedsSceneOutlinerWidgetConstructor::FEntityEditorTedsSceneOutlinerWidgetConstructor()
{}

void FEntityEditorTedsSceneOutlinerWidgetConstructor::GetWidgetPurposes(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams)
{
	using namespace UE::Editor::DataStorage;
	using UE::EntityEditor::Private::SceneGraphOutlinerPurposeNamespace;

	Super::GetWidgetPurposes(OutlinerParams);

	OutlinerParams.CellWidgetPurpose = IUiProvider::FPurposeInfo(SceneGraphOutlinerPurposeNamespace, "Cell", NAME_None).GeneratePurposeID();
	OutlinerParams.HeaderWidgetPurpose = IUiProvider::FPurposeInfo(SceneGraphOutlinerPurposeNamespace, "Header", NAME_None).GeneratePurposeID();
}

UE::Editor::DataStorage::FQueryDescription FEntityEditorTedsSceneOutlinerWidgetConstructor::GetQueryDescription() const
{
	using namespace UE::Editor::DataStorage;

	FQueryDescription QueryDescription = Super::GetQueryDescription();

	QueryDescription.ConditionTypes.Add(FQueryDescription::EOperatorType::SimpleNone);
	QueryDescription.ConditionOperators.AddZeroed_GetRef().Type = FEntityComponentTag::StaticStruct();

	// Add removed entities to the query filter 
	QueryDescription.ConditionTypes.Add(FQueryDescription::EOperatorType::SimpleAny);
	QueryDescription.ConditionOperators.AddZeroed_GetRef().Type = FPrefabRemovedEntityTag::StaticStruct();

	// Add the entities of the world that are not loaded, from the entity metadata
	UE::EntityEditor::MetaDataOutliner::AddToOutlinerQuery(QueryDescription);

	return QueryDescription;
}

void FEntityEditorTedsSceneOutlinerWidgetConstructor::GetAdditionalObserverQueries(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams)
{
	Super::GetAdditionalObserverQueries(OutlinerParams);

	// The base observers only match rows with an object, a folder or an actor desc; without this, hiding or showing an entity metadata row
	// would never reach the outliner. A hide is still only applied in a tick where the outliner refreshes its queries
	UE::EntityEditor::MetaDataOutliner::AddToObserverQueries(OutlinerParams);
}

void FEntityEditorTedsSceneOutlinerWidgetConstructor::GetTypeFilterCategories(TMap<FName, TArray<TSharedPtr<FFilterCategory>>>& OutTypeFilterCategoryMap) const
{
	Super::GetTypeFilterCategories(OutTypeFilterCategoryMap);

	// Also list the entity type filter in the Common section
	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
	if (const TSharedPtr<FFilterCategory> CommonCategory = LevelEditorModule.GetOutlinerFilterCategory(FLevelEditorOutlinerBuiltInCategories::Common()))
	{
		OutTypeFilterCategoryMap.FindOrAdd(verse::entity::StaticClass()->GetFName()).AddUnique(CommonCategory);
	}
}

void FEntityEditorTedsSceneOutlinerWidgetConstructor::GetFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TArray<TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	// Get all the filters defined in the default TEDS Outliner
	Super::GetFilters(DataStorage, Filters);

	const TSharedRef<FFilterCategory> SceneGraphClassFiltersCategory = MakeShared<FFilterCategory>(LOCTEXT("SceneGraph", "Scene Graph"), LOCTEXT("SceneGraphTooltip", "Filter by Scene Graph types"));

	Filters.Add(MakeShared<UE::Editor::Outliner::FTedsOutlinerFilter>(
		verse::entity::StaticClass(),
		SceneGraphClassFiltersCategory
	));

	const TSharedRef<FFilterCategory> SceneGraphFiltersCategory = MakeShared<FFilterCategory>(LOCTEXT("SceneGraphData", "Scene Graph Data"), LOCTEXT("SceneGraphDataTooltip", "Filter by Scene Graph information"));

	Filters.Add(MakeShared<UE::Editor::Outliner::FTedsOutlinerFilter>(
		"Prefab",
		LOCTEXT("PrefabFilterDisplayName", "Prefab"),
		LOCTEXT("PrefabFilterDisplayNameToolTip", "Filter for Prefabs"),
		NAME_None,
		SceneGraphFiltersCategory,
		DataStorage->RegisterQuery(
			Select()
			.Where()
			.All<FPrefabColumn>()
			.Compile())));

	Filters.Add(MakeShared<UE::Editor::Outliner::FTedsOutlinerFilter>(
		"FilterSubobjectPlaceholders",
		LOCTEXT("FilterSubobjectPlaceholdersDisplayName", "Subobject Placeholders"),
		BuildConstQueryFunction<bool>(
			[](TConstQueryContext<CurrentTableInfo> Context)
			{
				if (Context.CurrentTableHasColumns<FTypedElementPropertyBagPlaceholderTag>())
				{
					// Subobject placeholders (placeholders that are not entities or components) are not shown in the outliner
					return Context.CurrentTableHasColumns<FEntityTag>() || Context.CurrentTableHasColumns<FEntityComponentTag>();
				}

				return true;
			}),
		false /* bInteractiveFilter */
	));

	// Hide entity and component rows not readable from the current editing scope, checked via the per-field access specifier on the owning field row.
	// A row is only reachable when every ancestor below its editing scope root is readable too, so each ancestor's owning field is checked as well.
	TConstQueryFunction<bool> HideVerseInaccessibleFilter = BuildConstQueryFunction<bool>(
		[DataStorage](TConstQueryContext<CurrentRowInfo> Context) -> bool
		{
			using namespace UE::Editor::DataStorage;
			const RowHandle Row = Context.GetCurrentRow();

			// Always pass things that are not verse::entity, verse::component, placeholder rows for removed entities, and rows of entities that are not loaded
			if (!DataStorage->HasColumns<FEntityTag>(Row) &&
				!DataStorage->HasColumns<FEntityComponentTag>(Row) &&
				!DataStorage->HasColumns<FPrefabRemovedEntityTag>(Row) &&
				!UE::EntityEditor::MetaDataOutliner::IsMetaDataRow(*DataStorage, Row))
			{
				return true;
			}

			// A removed entity placeholder and an entity that is not loaded have no field representation today, use the ancestor path to decide for now
			// This will change in the future with more explicit verse representation of entity + component fields
			return UE::EntityEditor::AccessSpecifier::CanReachValueFieldFromScope(
				*DataStorage, Scope::GetCurrentScope(), Row, UE::EntityEditor::AccessSpecifier::EVisibleAs::OwnClass).bAllowed;
		});
	Filters.Add(MakeShared<UE::EntityEditor::Private::FHideVerseInaccessibleRowsFilter>(*DataStorage, MoveTemp(HideVerseInaccessibleFilter)));
}

void FEntityEditorTedsSceneOutlinerWidgetConstructor::GetShowOptionsFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TMap<FName, TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const
{
	using namespace UE::Editor::Outliner;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	Super::GetShowOptionsFilters(DataStorage, Filters);
	
	using namespace UE::Editor::DataStorage::Queries;

	const TConstQueryFunction<bool> HideRemovedEntitiesPredicate = BuildConstQueryFunction<bool>(
		[](TConstQueryContext<CurrentTableInfo> Context)
		{
			return !Context.CurrentTableHasColumns<FPrefabRemovedEntityTag>();
		});

	const FName HideRemovedEntitiesFilterName = TEXT("HideRemovedEntitiesFilter");
	Filters.Add(HideRemovedEntitiesFilterName, MakeShared<FTedsOutlinerFilter>(
		HideRemovedEntitiesFilterName,
		LOCTEXT("ToggleHideRemovedEntities", "Hide Removed Entities"),
		LOCTEXT("ToggleHideRemovedEntitiesToolTip", "When enabled, hides ghost rows for entities removed from prefab instances."),
		NAME_None,
		nullptr,
		HideRemovedEntitiesPredicate));
}

void FEntityEditorTedsSceneOutlinerWidgetConstructor::GetExpansionStateBridge(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams)
{
	using namespace UE::Editor::DataStorage;
	using UE::EntityEditor::Private::LookupOutlinerRow;

	// Let the base class hook up main Scene outliner behavior first
	Super::GetExpansionStateBridge(OutlinerParams);

	// The object path survives reinstancing and rename redirection. The mapping key is scoped by OutlinerId so two outliners
	// showing the same entity keep independent state. Eventually this functionality will be replaced by full on-disk persistence
	auto FindStableUIRow = [OutlinerId = TabIdentifier](ICoreProvider* Storage, RowHandle Row, bool bCreateIfMissing) -> RowHandle
	{
		if (!Storage || !Storage->HasColumns<FEntityTag>(Row))
		{
			return InvalidRowHandle;
		}

		const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(Row);
		if (!ObjectColumn || !ObjectColumn->Object.IsValid())
		{
			return InvalidRowHandle;
		}

		// GetPathName produces the same string an FSoftObjectPath would, without the outer chain walk, the wide/UTF8
		// round trip and the intermediate allocations. The lookup only needs a view, so only the create path allocates.
		TStringBuilder<288> KeyBuilder;
		KeyBuilder << OutlinerId << TEXT('.');
		ObjectColumn->Object.Get()->GetPathName(nullptr, KeyBuilder);

		RowHandle UIRow = Storage->LookupMappedRow(TableViewerUIRowMappingDomain, FMapKeyView(KeyBuilder.ToView()));
		if (Storage->IsRowAvailable(UIRow))
		{
			return UIRow;
		}

		if (bCreateIfMissing)
		{
			const TableHandle Table = Storage->FindTable(TableViewerUtils::GetRowWidgetTableName());
			if (Table == InvalidTableHandle)
			{
				return InvalidRowHandle;
			}

			UIRow = Storage->AddRow(Table);
			Storage->MapRow(TableViewerUIRowMappingDomain, FMapKey(FString(KeyBuilder.ToView())), UIRow);
			
			const RowHandle OutlinerRow = LookupOutlinerRow(Storage, OutlinerId);
			if (Storage->IsRowAvailable(OutlinerRow))
			{
				const FHierarchyHandle Hierarchy = Storage->FindHierarchyByName(TableViewerUtils::GetWidgetHierarchyName());
				if (Storage->IsValidHierarchyHandle(Hierarchy))
				{
					Storage->SetParentRow(Hierarchy, UIRow, OutlinerRow);
				}
			}

			return UIRow;
		}

		return InvalidRowHandle;
	};

	TFunction<bool(RowHandle)> BaseGet = MoveTemp(OutlinerParams.ExpansionStateBridge.GetExpansionState);
	TFunction<void(RowHandle, bool)> BaseSet = MoveTemp(OutlinerParams.ExpansionStateBridge.SetExpansionState);

	OutlinerParams.ExpansionStateBridge.GetExpansionState = [BaseGet, FindStableUIRow](RowHandle Row) -> bool
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (const RowHandle UIRow = FindStableUIRow(Storage, Row, false); Storage->IsRowAvailable(UIRow))
			{
				return Storage->HasColumns<FExpandedInUITag>(UIRow);
			}
		}
		// Fall back to base behavior
		return BaseGet.IsSet() ? BaseGet(Row) : true;
	};

	OutlinerParams.ExpansionStateBridge.SetExpansionState = [BaseSet, FindStableUIRow](RowHandle Row, bool bIsExpanded)
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			Storage && Storage->HasColumns<FEntityTag>(Row))
		{
			if (const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(Row);
				ObjectColumn && ObjectColumn->Object.IsValid())
			{
				if (const RowHandle UIRow = FindStableUIRow(Storage, Row, bIsExpanded); Storage->IsRowAvailable(UIRow))
				{
					if (bIsExpanded)
					{
						Storage->AddColumns<FExpandedInUITag>(UIRow);
					}
					else
					{
						Storage->RemoveColumns<FExpandedInUITag>(UIRow);
					}
				}
				return;
			}
		}

		if (BaseSet.IsSet())
		{
			BaseSet(Row, bIsExpanded);
		}
	};
}

void FEntityEditorTedsSceneOutlinerWidgetConstructor::GetInitializeViewMenuExtender(UE::Editor::Outliner::FTedsOutlinerParams& OutlinerParams)
{
	using namespace UE::Editor::Outliner;

	Super::GetInitializeViewMenuExtender(OutlinerParams);

	FOnExtendViewMenu BaseInitializeViewMenuExtender = MoveTemp(OutlinerParams.OnInitializeViewMenuExtender);
	OutlinerParams.OnInitializeViewMenuExtender = FOnExtendViewMenu::CreateLambda([BaseInitializeViewMenuExtender](TSharedPtr<FExtender> Extender)
	{
		BaseInitializeViewMenuExtender.ExecuteIfBound(Extender);

		// Not a show filter since it doesn't filter rows and is shared across outliners. 
		// The outliner "Options" section directly follows the "Show" section and there is no hook for the end of "Show", so adding the entry before "Options" places it at the bottom of "Show".
		Extender->AddMenuExtension("OutlinerSelectionOptions", EExtensionHook::Before, nullptr, FMenuExtensionDelegate::CreateLambda([](FMenuBuilder& MenuBuilder)
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("ShowEntityGuidsLabel", "Show Entity GUIDs"),
				LOCTEXT("ShowEntityGuidsTooltip", "Show the GUID suffix of entity names in the Outliner."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([]()
					{
						USceneGraphEditorSettings* Settings = GetMutableDefault<USceneGraphEditorSettings>();
						Settings->bShowEntityGuidsInOutliner = !Settings->bShowEntityGuidsInOutliner;
						Settings->SaveConfig();

						// Broadcasts USceneGraphEditorSettings::OnSettingChanged so every outliner showing entities can update
						FPropertyChangedEvent PropertyChangedEvent(USceneGraphEditorSettings::StaticClass()->FindPropertyByName(
							GET_MEMBER_NAME_CHECKED(USceneGraphEditorSettings, bShowEntityGuidsInOutliner)));
						Settings->PostEditChangeProperty(PropertyChangedEvent);
					}),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([]()
					{
						return GetDefault<USceneGraphEditorSettings>()->bShowEntityGuidsInOutliner;
					})
				),
				NAME_None,
				EUserInterfaceActionType::ToggleButton
			);
		}));
	});
}

void FEntityEditorTedsSceneOutlinerWidgetConstructor::PostOutlinerCreated(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle OutlinerRow, const UE::Editor::Outliner::FTedsOutlinerParams& Params)
{
	using namespace UE::Editor::DataStorage;

	Super::PostOutlinerCreated(DataStorage, OutlinerRow, Params);

	if (!DataStorage || !DataStorage->IsRowAvailable(OutlinerRow))
	{
		return;
		
	}

	// Keep the outliner row's FHideEntityGuidsTag in sync with USceneGraphEditorSettings::bShowEntityGuidsInOutliner
	auto ApplyShowEntityGuids = [DataStorage, OutlinerRow]()
	{
		if (DataStorage->IsRowAvailable(OutlinerRow))
		{
			if (GetDefault<USceneGraphEditorSettings>()->bShowEntityGuidsInOutliner)
			{
				DataStorage->RemoveColumn<FHideEntityGuidsTag>(OutlinerRow);
			}
			else
			{
				DataStorage->AddColumn<FHideEntityGuidsTag>(OutlinerRow);
			}
		}
	};
	ApplyShowEntityGuids();

	if (const FSceneOutlinerColumn* OutlinerColumn = DataStorage->GetColumn<FSceneOutlinerColumn>(OutlinerRow))
	{
		if (TSharedPtr<ISceneOutliner> Outliner = OutlinerColumn->Outliner.Pin())
		{
			// Registered for the full refreshes the entity metadata mirrors ask for. Needed, not only faster: without one the outliner keeps
			// showing a metadata row that was hidden, and can miss a hidden row that is shown again. Also used for a large batch of new rows
			UE::EntityEditor::MetaDataOutliner::RegisterOutliner(Outliner);

			GetMutableDefault<USceneGraphEditorSettings>()->OnSettingChanged().AddSPLambda(Outliner.Get(),
				[ApplyShowEntityGuids](UObject*, FPropertyChangedEvent& PropertyChangedEvent)
				{
					const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();
					if (PropertyName.IsNone() || PropertyName == GET_MEMBER_NAME_CHECKED(USceneGraphEditorSettings, bShowEntityGuidsInOutliner))
					{
						ApplyShowEntityGuids();
					}
				});
		}
	}
}

#undef LOCTEXT_NAMESPACE
