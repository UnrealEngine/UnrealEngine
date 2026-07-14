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
#include "LevelEditor.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "Modules/ModuleManager.h"
#include "SceneOutlinerModule.h"
#include "TedsOutlinerHelpers.h"
#include "TedsOutlinerImpl.h"
#include "TedsOutlinerModule.h"
#include "TedsOutlinerFilter.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "TypedElementOutliner/TedsHybridOutlinerHelpers.h"
#include "TypedElementOutliner/ActorCompatibility/TEDSActorOutlinerMode.h"
#include "UObject/SoftObjectPath.h"
#include "EntityNameHelpers.h"

#define LOCTEXT_NAMESPACE "TedsEntityEditorSceneOutlinerWidget"

// Aggregator for the TEDS Scene-Graph Outliner bundle. Flipping this rewrites four sub-CVars
// UEFN's Valkyrie editor module changes this CVar based on whatever gate they care about
static bool bValkyrieUseTedsOutliner = true;
static FAutoConsoleVariableRef CVarValkyrieUseTedsOutliner(
	TEXT("Valkyrie.UseTedsOutliner"),
	bValkyrieUseTedsOutliner,
	TEXT("When 1, applies the TEDS Scene-Graph Outliner bundle: switches TEDS.UI.SetOutlinerPurpose to "
		 "TedsSGOutliner and turns on TEDS.RevisionControl.AutoPopulateState and TEDS.UI.UseNewRevisionControlWidgets. "
		 "When 0, it restores HybridOutliner and clears the three bools."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InCVar)
	{
		auto CvarSetByIni = [](IConsoleVariable* CVar)
		{
			const uint32 Flags = CVar->GetFlags();
			const uint32 SetBy = Flags & ECVF_SetByMask;
			return SetBy == ECVF_SetByProjectSetting
				|| SetBy == ECVF_SetBySystemSettingsIni
				|| SetBy == ECVF_SetByConsoleVariablesIni
                || SetBy == ECVF_SetByDeviceProfile 
                || (Flags & ECVF_CreatedFromIni) != 0;
		};
      
		const bool bUseTedsOutliner = InCVar->GetBool();
		IConsoleManager& ConsoleManager = IConsoleManager::Get();
		if (IConsoleVariable* AutoPopulateCVar = ConsoleManager.FindConsoleVariable(TEXT("TEDS.RevisionControl.AutoPopulateState"));
			AutoPopulateCVar && !CvarSetByIni(AutoPopulateCVar))
		{
			AutoPopulateCVar->Set(bUseTedsOutliner, ECVF_SetByCode);
		}
		if (IConsoleVariable* NewSCCWidgetsCVar = ConsoleManager.FindConsoleVariable(TEXT("TEDS.UI.UseNewRevisionControlWidgets"));
			NewSCCWidgetsCVar && !CvarSetByIni(NewSCCWidgetsCVar))
		{
			NewSCCWidgetsCVar->Set(bUseTedsOutliner, ECVF_SetByCode);
		}
		if (IConsoleVariable* FolderTypedElementsCVar = ConsoleManager.FindConsoleVariable(TEXT("TEDS.Feature.Folders.TypedElements"));
			FolderTypedElementsCVar && !CvarSetByIni(FolderTypedElementsCVar))
		{
			FolderTypedElementsCVar->Set(bUseTedsOutliner, ECVF_SetByCode);
		}
		if (IConsoleVariable* PurposeCVar = ConsoleManager.FindConsoleVariable(TEXT("TEDS.UI.SetOutlinerPurpose")))
		{
			PurposeCVar->Set(bUseTedsOutliner ? TEXT("TedsSGOutliner") : TEXT("HybridOutliner"), ECVF_SetByCode);
		}
	}));

namespace UE::Editor::DataStorage
{
	// If the Row is an Entity, strip the Guid from the label before returning
	// If the Row is not an Entity, return the Label without modifying it
	static FString GetGuidStrippedLabel(const ICoreProvider& Storage, const RowHandle& Row, const FTypedElementLabelColumn* LabelColumn)
	{
		FString Label;
		if (LabelColumn)
		{
			Label = LabelColumn->Label;
			if (Storage.HasColumns<FEntityTag>(Row))
			{
				FName LabelFName = FName(*LabelColumn->Label);
				UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
				if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(LabelFName, &Result))
				{
					Label = Result.PlainName.Left(Result.SuffixIndex);
				}
			}
		}
		return Label;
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
			// Compare using the same encoded key that CalculatePrefix emits so the
			// HybridSort's prefix buckets and comparator tiebreaker stay consistent.
			// Must use CompareNaturalSortKeys (not FString::Compare) because the encoded
			// key contains embedded 0x0000 TCHARs that would truncate strcmp-based compares.
			// If Left or Right are entities, strip the GUID before comparison
			FString LeftLabel = GetGuidStrippedLabel(Storage, Left, LeftLabelColumn);
			FString RightLabel = GetGuidStrippedLabel(Storage, Right, RightLabelColumn);
			return CompareNaturalSortKeys(
				BuildNaturalSortKey(LeftLabel),
				BuildNaturalSortKey(RightLabel));
		}
		return 0;
	}

	FPrefixInfo FEntityEditorTedsSceneOutlinerLabelWidgetSorter::CalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const
	{
		if (const FTypedElementLabelColumn* LabelColumn = Storage.GetColumn<FTypedElementLabelColumn>(Row))
		{
			// strip Guid if row is an entity
			FString Label = GetGuidStrippedLabel(Storage, Row, LabelColumn);
			const FString SortKey = BuildNaturalSortKey(Label);
			return CreateSortPrefix(ByteIndex, GetTypeInfoPriorityForRow(Storage, Row), TSortStringView(FSortCaseSensitive{}, SortKey));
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
	QueryDescription.ConditionOperators.AddZeroed_GetRef().Type = FPrefabRemovedEntityColumn::StaticStruct();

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
			return !Context.CurrentTableHasColumns<FPrefabRemovedEntityColumn>();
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

	// FSoftObjectPath survives reinstancing and rename redirection. The mapping key is scoped by OutlinerId so two outliners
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

		const FString KeyString = FString::Printf(TEXT("%s.%s"), *OutlinerId.ToString(),
			*FSoftObjectPath::ConstructFromObject(ObjectColumn->Object.Get()).ToString());
		const FMapKey Key = FMapKey(KeyString);
		RowHandle UIRow = Storage->LookupMappedRow(TableViewerUIRowMappingDomain, Key);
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
			Storage->MapRow(TableViewerUIRowMappingDomain, Key, UIRow);
			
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
