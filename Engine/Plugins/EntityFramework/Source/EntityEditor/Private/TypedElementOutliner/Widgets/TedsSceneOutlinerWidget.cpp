// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsSceneOutlinerWidget.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Columns/SceneOutlinerColumns.h"
#include "Columns/SlateHeaderColumns.h"
#include "Compatibility/SceneOutlinerRowHandleColumn.h"
#include "DataStorage/Features.h"
#include "Entity.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Sorting/NaturalSortKey.h"
#include "TedsActorTableNames.h"
#include "ILevelEditor.h"
#include "IVerseAccessSpecifierProvider.h"
#include "LevelEditor.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "SceneGraphEditorUtil.h"
#include "SceneOutlinerModule.h"
#include "TedsOutlinerHelpers.h"
#include "TedsOutlinerImpl.h"
#include "TedsOutlinerModule.h"
#include "TedsOutlinerFilter.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "TypedElementOutliner/TedsHybridOutlinerHelpers.h"
#include "TypedElementOutliner/ActorCompatibility/TEDSActorOutlinerMode.h"
#include "EntityNameHelpers.h"

#define LOCTEXT_NAMESPACE "TedsEntityEditorSceneOutlinerWidget"

namespace UE::Editor::DataStorage
{
	// If the Row is an Entity, strip the Guid from the label before returning
	// If the Row is not an Entity, return the Label without modifying it
	static FString GetGuidStrippedLabel(const ICoreProvider& Storage, const RowHandle& Row, const FTypedElementLabelColumn* LabelColumn)
	{
		if (LabelColumn)
		{
			if (const TableHandle Table = Storage.FindTable(Row); Storage.TableHasColumns<FEntityTag>(Table))
			{
				FName LabelFName = FName(*LabelColumn->Label);
				UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
				if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(LabelFName, &Result))
				{
					return Result.PlainName.Left(Result.SuffixIndex);
				}
			}
			return LabelColumn->Label;
		}
		return FString();
	}
	
	int32 FEntityEditorTedsSceneOutlinerLabelWidgetSorter::GetSortBatchSize() const
	{
		return 250;
	}
	

	FText FEntityEditorTedsSceneOutlinerLabelWidgetSorter::GetShortName() const
	{
		return LOCTEXT("FEntityEditorTedsSceneOutlinerLabelWidgetSorter", "Teds Scene Outliner Label Sorter");
	}

	int32 FEntityEditorTedsSceneOutlinerLabelWidgetSorter::Compare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const
	{
		const int32 LeftTypePriority = GetTypeInfoPriorityForRow(Storage, Left);
		const int32 RightTypePriority = GetTypeInfoPriorityForRow(Storage, Right);
		if (LeftTypePriority != RightTypePriority)
		{
			return LeftTypePriority - RightTypePriority;
		}

		const FTypedElementLabelColumn* LeftLabelColumn = Storage.GetColumn<FTypedElementLabelColumn>(Left);
		const FTypedElementLabelColumn* RightLabelColumn = Storage.GetColumn<FTypedElementLabelColumn>(Right);
		if (LeftLabelColumn && RightLabelColumn)
		{
			// If Left or Right are entities, strip the GUID before comparison
			FString LeftLabel = GetGuidStrippedLabel(Storage, Left, LeftLabelColumn);
			FString RightLabel = GetGuidStrippedLabel(Storage, Right, RightLabelColumn);
			
			TStringBuilder<128> LeftKey;
			TStringBuilder<128> RightKey;
			AppendNaturalSortKey(LeftKey, LeftLabel);
			AppendNaturalSortKey(RightKey, RightLabel);

			const int32 NaturalOrderResult = CompareNaturalSortKeys(LeftKey.ToView(), RightKey.ToView());
			if (NaturalOrderResult != 0)
			{
				return NaturalOrderResult;
			}

			return LeftLabel.Compare(RightLabel, ESearchCase::CaseSensitive);
		}
		return 0;
	}

	FPrefixInfo FEntityEditorTedsSceneOutlinerLabelWidgetSorter::CalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const
	{
		if (const FTypedElementLabelColumn* LabelColumn = Storage.GetColumn<FTypedElementLabelColumn>(Row))
		{
			// strip Guid if row is an entity
			FString Label = GetGuidStrippedLabel(Storage, Row, LabelColumn);

			TStringBuilder<128> SortKey;
			AppendNaturalSortKey(SortKey, Label);
			SortKey.AppendChar(static_cast<TCHAR>(0x00));
			SortKey.Append(Label);

			return CreateSortPrefix(ByteIndex, GetTypeInfoPriorityForRow(Storage, Row), TSortStringView(FSortCaseSensitive{}, SortKey.ToView()));
		}
		return CreateSortPrefix(ByteIndex, -1);
	}
}

namespace UE::EntityEditor::Private
{
	UE::Editor::DataStorage::RowHandle LookupOutlinerRow(const UE::Editor::DataStorage::ICoreProvider* Storage, const FName OutlinerId)
	{
		using namespace UE::Editor::DataStorage;
		if (!Storage || OutlinerId.IsNone())
		{
			return InvalidRowHandle;
		}
		return Storage->LookupMappedRow(UE::Editor::Outliner::OutlinerMappingDomain, FMapKey(OutlinerId));
	}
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
}

void UEntityEditorSceneOutlinerWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorageUi.RegisterWidgetFactory<FEntityEditorHybridSceneOutlinerWidgetConstructor>(DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo(
		"LevelEditor", "SceneOutliner", "HybridOutliner").GeneratePurposeID()));

	DataStorageUi.RegisterWidgetFactory<FEntityEditorTedsSceneOutlinerWidgetConstructor>(DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo(
		"LevelEditor", "SceneOutliner", "TedsSGOutliner").GeneratePurposeID()));

	DataStorageUi.RegisterWidgetFactory<FEntityEditorTedsSceneOutlinerLabelHeaderConstructor>(DataStorageUi.FindPurpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo(
		"SceneOutliner", "Header", NAME_None).GeneratePurposeID()),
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

UE::Editor::DataStorage::FQueryDescription FEntityEditorTedsSceneOutlinerWidgetConstructor::GetQueryDescription() const
{
	using namespace UE::Editor::DataStorage;

	FQueryDescription QueryDescription = Super::GetQueryDescription();

	QueryDescription.ConditionTypes.Add(FQueryDescription::EOperatorType::SimpleNone);
	QueryDescription.ConditionOperators.AddZeroed_GetRef().Type = FEntityComponentTag::StaticStruct();

	// Add removed entities to the query filter 
	QueryDescription.ConditionTypes.Add(FQueryDescription::EOperatorType::SimpleAny);
	QueryDescription.ConditionOperators.AddZeroed_GetRef().Type = FPrefabRemovedEntityTag::StaticStruct();

	return QueryDescription;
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

			// Always pass things that are not verse::entity, verse::component, and placeholder rows for removed entities
			if (!DataStorage->HasColumns<FEntityTag>(Row) &&
				!DataStorage->HasColumns<FEntityComponentTag>(Row) &&
				!DataStorage->HasColumns<FPrefabRemovedEntityTag>(Row))
			{
				return true;
			}

			// A removed entity placeholder has not field representation today, use the ancestor path to decide for now
			// This will change in the future with more explicit verse representation of entity + component fields
			return UE::SceneGraphEditorUtil::CanReachValueFieldFromScope(
				*DataStorage, Scope::GetCurrentScope(), Row, EAccessResult::Full);
		});
	Filters.Add(MakeShared<UE::Editor::Outliner::FTedsOutlinerFilter>(
		FName(TEXT("HideVerseInaccessibleRows")),
		FText::GetEmpty(),
		MoveTemp(HideVerseInaccessibleFilter),
		/*bInteractiveFilter=*/ false,
		/*bActiveByDefault=*/ true));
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

FEntityEditorTedsSceneOutlinerLabelHeaderConstructor::FEntityEditorTedsSceneOutlinerLabelHeaderConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FEntityEditorTedsSceneOutlinerLabelHeaderConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	DataStorage->AddColumn(WidgetRow, FHeaderWidgetSizeColumn
		{
			.ColumnSizeMode = EColumnSizeMode::Fill,
			.Width = 5.0f
		});
	return SNew(STextBlock)
		.Text(LOCTEXT("EntityEditorSceneOutlinerLabelHeaderText", "Item Label"));
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FEntityEditorTedsSceneOutlinerLabelHeaderConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	return TArray<TSharedPtr<const FColumnSorterInterface>>(
		{
			MakeShared<FEntityEditorTedsSceneOutlinerLabelWidgetSorter>()
		});
}

#undef LOCTEXT_NAMESPACE
