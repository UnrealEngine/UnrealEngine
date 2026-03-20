// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsOutlinerModule.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "LevelEditor.h"
#include "LevelEditorContextMenu.h"
#include "SceneOutlinerHelpers.h"
#include "SceneOutlinerPublicTypes.h"
#include "TedsOutlinerMode.h"
#include "TedsOutlinerFilter.h"
#include "WorkspaceMenuStructureModule.h"
#include "WorkspaceMenuStructure.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Columns/TedsActorComponentCompatibilityColumns.h"
#include "Columns/TedsActorMobilityColumns.h"
#include "Columns/TedsActorSocketColumns.h"
#include "TedsAlertColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Modules/ModuleManager.h"
#include "Compatibility/SceneOutlinerTedsBridge.h"
#include "Compatibility/SceneOutlinerRowHandleColumn.h"
#include "Layers/Columns/LayersColumns.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "TedsOutlinerModule"

namespace UE::Editor::Outliner
{
	namespace Private
	{
		static bool bUseNewRevisionControlWidgets = false;
		static bool bUseFavoritesWidgets = false;
	} // namespace Private

	void RefreshLevelEditorTedsOutliner(bool bAlwaysInvoke)
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
		FTedsOutlinerModule& TedsOutlinerModule = FModuleManager::GetModuleChecked<FTedsOutlinerModule>("TedsOutliner");
		FName TabId = TedsOutlinerModule.GetTedsOutlinerTabName();

		TSharedPtr<FTabManager> LevelEditorTabManager = LevelEditorModule.GetLevelEditorTabManager();
		if(bAlwaysInvoke || LevelEditorTabManager->FindExistingLiveTab(TabId))
		{
			LevelEditorTabManager->TryInvokeTab(TabId);
		}
	}
	
	static FAutoConsoleVariableRef CVarUseNewRevisionControlWidgets(
		TEXT("TEDS.UI.UseNewRevisionControlWidgets"),
		Private::bUseNewRevisionControlWidgets,
		TEXT("Use new TEDS-based source control widgets in the Outliner (requires TEDS-Outliner to be enabled)")
		, FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			RefreshLevelEditorTedsOutliner(false);
		}));

	static FAutoConsoleVariableRef CVarUseFavoritesWidgets(
		TEXT("UnifiedFavorites.LevelEditorOutliner.Widget"),
		Private::bUseFavoritesWidgets,
		TEXT("Use unified favorites in the Level Editor Outliner (requires TEDS-Outliner to be enabled)")
		, FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
			{
				RefreshLevelEditorTedsOutliner(false);
			}));

	// CVar to summon the TEDS-Outliner as a separate tab
	static FAutoConsoleCommand OpenTableViewerConsoleCommand(
		TEXT("TEDS.UI.OpenTedsOutliner"),
		TEXT("Spawn the test TEDS-Outliner Integration."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			RefreshLevelEditorTedsOutliner(true);
		}));

FTedsOutlinerModule::FTedsOutlinerModule()
{
}

TSharedRef<ISceneOutliner> FTedsOutlinerModule::CreateTedsOutliner(const FSceneOutlinerInitializationOptions& InInitOptions, const FTedsOutlinerParams& InInitTedsOptions) const
{
	using namespace UE::Editor::DataStorage;
	ensureMsgf(AreEditorDataStorageFeaturesEnabled(), TEXT("Unable to initialize the Teds-Outliner before TEDS itself is initialized."));
	
	FSceneOutlinerInitializationOptions InitOptions(InInitOptions);
	FTedsOutlinerParams InitTedsOptions(InInitTedsOptions);

	InitOptions.ModeFactory = FCreateSceneOutlinerMode::CreateLambda([&InitTedsOptions](SSceneOutliner* Outliner)
	{
		InitTedsOptions.SceneOutliner = Outliner;
		
		return new FTedsOutlinerMode(InitTedsOptions);
	});

	// Explicitly set the priority Index to greater than high-priority icon columns since the Label Column
	// is manually added to the ColumnMap right now and cannot use dynamic priority grouping
	constexpr int LabelColumnPriorityIndex = 10;
	// Explicitly set the priority Index to one less than the Label Priority since we cannot use priority groups (not
	// passed in as a TEDS Column), and we want it to appear after high-priority icon columns but before the Label Column.
	constexpr int RowHandleColumnPriorityIndex = LabelColumnPriorityIndex - 1;
	
	// Add the custom column that displays row handles
	if (InInitTedsOptions.bShowRowHandleColumn)
	{
		InitOptions.ColumnMap.Add(FSceneOutlinerRowHandleColumn::GetID(),
			FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Invisible, RowHandleColumnPriorityIndex,
				FCreateSceneOutlinerColumn::CreateLambda([](ISceneOutliner& InSceneOutliner)
				{
					return MakeShareable(new FSceneOutlinerRowHandleColumn(InSceneOutliner));
				})));
	}
	
	InitOptions.ColumnMap.Add(FSceneOutlinerBuiltInColumnTypes::Label(),
		FSceneOutlinerColumnInfo(
			ESceneOutlinerColumnVisibility::Visible,
			LabelColumnPriorityIndex,
			FCreateSceneOutlinerColumn(),
			false));
	
	TSharedRef<ISceneOutliner> TedsOutlinerShared = SNew(SSceneOutliner, InitOptions);
	
	return TedsOutlinerShared;
}

void FTedsOutlinerModule::StartupModule()
{
	IModuleInterface::StartupModule();

	TedsOutlinerTabName = TEXT("LevelEditorTedsOutliner");
	RegisterLevelEditorTedsOutlinerTab();
}

void FTedsOutlinerModule::ShutdownModule()
{
	UnregisterLevelEditorTedsOutlinerTab();
	IModuleInterface::ShutdownModule();
}

FTedsOutlinerColumnDescription FTedsOutlinerModule::GetLevelEditorTedsOutlinerColumnDescription()
{
	using namespace UE::Editor::DataStorage::Columns;
	using EColumnPriorityGroup = FTedsOutlinerColumnParams::EColumnPriorityGroup;
		
	TArray<TWeakObjectPtr<const UScriptStruct>> OutColumns({
		FVisibleInEditorColumn::StaticStruct(),
		FTedsPrimaryPackageObjectTag::StaticStruct(),
		FTypedElementClassTypeInfoColumn::StaticStruct(),
		FLevelColumn::StaticStruct(), // PackageShortName
		FTedsActorMobilityColumn::StaticStruct(),
		FEditorDataStorageActorLayersColumn::StaticStruct(),
		FTedsActorSocketColumn::StaticStruct(),
		FUObjectIdNameColumn::StaticStruct(),
		FAlertColumn::StaticStruct(),
		FChildAlertColumn::StaticStruct()});

	if (CVarUseFavoritesWidgets->GetBool())
	{
		OutColumns.Add(FFavoriteTag::StaticStruct());
	}

	if (CVarUseNewRevisionControlWidgets->GetBool())
	{
		OutColumns.Add(FTypedElementPackageReference::StaticStruct());
	}

	TMap<TWeakObjectPtr<const UScriptStruct>, FTedsOutlinerColumnParams> OutColumnParams
	{
		{FVisibleInEditorColumn::StaticStruct(), FTedsOutlinerColumnParams(EColumnPriorityGroup::Left)},
		{FTedsPrimaryPackageObjectTag::StaticStruct(), FTedsOutlinerColumnParams(EColumnPriorityGroup::Left)},
	};
	
	return FTedsOutlinerColumnDescription(OutColumns, OutColumnParams);
}

TSharedRef<SWidget> FTedsOutlinerModule::CreateLevelEditorTedsOutliner()
{
	if(!DataStorage::AreEditorDataStorageFeaturesEnabled())
	{
		return SNew(STextBlock)
		.Text(LOCTEXT("TEDSPluginNotEnabledText", "You need to enable the Typed Element Data Storage plugin to see the table viewer!"));
	}

	using namespace DataStorage::Queries;

	Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	// The Outliner is populated with Actors and Entities
	const FQueryDescription OutlinerQueryDescription =
		Select()
		.Where()
			.All<FTypedElementUObjectColumn, FTypedElementLabelColumn, FTypedElementWorldColumn>()
			.None<FHideRowFromUITag>()
		.Compile();

	FSceneOutlinerInitializationOptions InitOptions;
	InitOptions.bShowHeaderRow = true;
	InitOptions.FilterBarOptions.bHasFilterBar = true;
	InitOptions.bShowTransient = true;
	InitOptions.OutlinerIdentifier = "TEDSOutliner";

	// Similar to what is done in SLevelEditor::CreateSceneOutliner, bind a callback that adjusts 
	//  the context menu to have all the level editor context menu sections.
	TWeakPtr<ILevelEditor> WeakLevelEditor;
	if (const FLevelEditorModule* const LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
	{
		WeakLevelEditor = LevelEditorModule->GetLevelEditorInstance();
	}
	InitOptions.ModifyContextMenu.BindLambda([WeakLevelEditor](FName& OutMenuName, FToolMenuContext& MenuContext)
	{
		static const FName ContextMenuName = "LevelEditor.TedsOutliner.ContextMenu";
		FLevelEditorContextMenu::RegisterAsDerivedMenu(ContextMenuName, OutMenuName);
		OutMenuName = ContextMenuName;

		if (WeakLevelEditor.IsValid())
		{
			FLevelEditorContextMenu::InitMenuContext(MenuContext, WeakLevelEditor, ELevelEditorMenuContext::SceneOutliner);
		}
	});

	FTedsOutlinerParams Params(nullptr);
	Params.QueryDescription = OutlinerQueryDescription;
	Params.ColumnDescription = GetLevelEditorTedsOutlinerColumnDescription();
	
	const TArray<FHierarchyHandle> Hierarchies{
		Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		};
	
	Params.HierarchyData = MakeShared<FTedsOutlinerMultiHierarchyInterface>(MakeShared<FHierarchyViewerMultiData>(*Storage, Hierarchies));
	
	Params.Filters.Add(MakeShared<FTedsOutlinerFilter>(AActor::StaticClass()));
	Params.Filters.Add(MakeShared<FTedsSceneOutlinerWorldFilter>(TEXT("WorldFilter")));
	
	/** Example ways to create filters using query descriptions and functions
	 * Note QueryDescriptions should always be used over QueryFunctions when possible as they are more performant
	 * Params.Filters.Emplace(
	 * 	...
	 *	Storage->RegisterQuery(
	 *		Select()
	 *		.Where(TColumn<FActorComponentTypeTag>())
	 *		.Compile()));
	 *
	 * Params.Filters.Emplace(
	 *	...
	 *	[](TQueryContext<SingleRowInfo> Context, const FTedsActorMobilityColumn& MobilityColumn)
	 *	{
	 *		return MobilityColumn.Mobility == EComponentMobility::Static;
	 *	});
	 */
	AddFavoriteFilters(Params);
	
	const FLevelEditorModule* const LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	if (LevelEditorModule)
	{
		if (auto LevelEditor = LevelEditorModule->GetLevelEditorInstance().Pin())
		{
			Params.SelectionSet = LevelEditor->GetMutableElementSelectionSet();
		}
	}
	
	TSharedRef<ISceneOutliner> TEDSOutlinerShared = CreateTedsOutliner(InitOptions, Params);
	
	return TEDSOutlinerShared;
}

void FTedsOutlinerModule::AddFavoriteFilters(FTedsOutlinerParams& Params) const
{
	const TSharedRef<FFilterCategory> FavoriteFiltersCategory = MakeShared<FFilterCategory>(LOCTEXT("FavoriteFilters", "Favorites"), LOCTEXT("FavoriteFiltersTooltip", "Filter by Favorite state"));

	// Create the filter
	Params.Filters.Add(MakeShared<FTedsOutlinerFilter>(
		"FilterByFavorites",
		LOCTEXT("FavoriteFilterDisplayName", "Favorite"),
		LOCTEXT("FavoriteFilterDisplayNameToolTip", "Filter by Favorites"),
		FName("Icons.Star"),
		FavoriteFiltersCategory,
		Storage->RegisterQuery(
			Select()
			.Where()
			.All<FFavoriteTag>()
			.Compile())
		));
}

TSharedRef<SDockTab> FTedsOutlinerModule::OpenLevelEditorTedsOutliner(const FSpawnTabArgs& SpawnTabArgs)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			CreateLevelEditorTedsOutliner()
		];
}

// The TEDS-Outliner as a separate tab
void FTedsOutlinerModule::RegisterLevelEditorTedsOutlinerTab()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
		
	LevelEditorTabManagerChangedHandle = LevelEditorModule.OnTabManagerChanged().AddLambda([this]()
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");

		TSharedPtr<FTabManager> LevelEditorTabManager = LevelEditorModule.GetLevelEditorTabManager();

		LevelEditorTabManager->RegisterTabSpawner(TedsOutlinerTabName, FOnSpawnTab::CreateRaw(this, &FTedsOutlinerModule::OpenLevelEditorTedsOutliner))
		.SetDisplayName(LOCTEXT("TedsOutlinerTabName", "Data-Driven Outliner (Experimental)"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorOutlinerCategory())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Outliner"))
		.SetAutoGenerateMenuEntry(false); // This can only be summoned from the Cvar now
	
	});
}

void FTedsOutlinerModule::UnregisterLevelEditorTedsOutlinerTab()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
	LevelEditorModule.OnTabManagerChanged().Remove(LevelEditorTabManagerChangedHandle);
	TSharedPtr<FTabManager> LevelEditorTabManager = LevelEditorModule.GetLevelEditorTabManager();
}

FName FTedsOutlinerModule::GetTedsOutlinerTabName()
{
	return TedsOutlinerTabName;
}

FTedsSceneOutlinerWorldFilter::FTedsSceneOutlinerWorldFilter(const FName& InFilterName, const TWeakObjectPtr<UWorld>& InSpecifiedWorldToDisplay)
		: FTedsOutlinerFilter(
          	InFilterName,
          	FText(), 
          	Queries::BuildQueryFunction<bool>([this](TQueryContext<RowBatchInfo> Context, TResult<bool>& Result, TConstBatch<FTypedElementWorldColumn> WorldColumns)
			  {
				  QueryFunction(Context, Result, WorldColumns);
			  }),
          	false)
		, SpecifiedWorldToDisplay(InSpecifiedWorldToDisplay)
{
	BuildWorldFilter();
	if (GEditor)
	{
		GEditor->OnLevelActorListChanged().AddRaw(this, &FTedsSceneOutlinerWorldFilter::BuildWorldFilter);
	}
}

FTedsSceneOutlinerWorldFilter::~FTedsSceneOutlinerWorldFilter()
{
	if (GEditor)
	{
		GEditor->OnLevelActorListChanged().RemoveAll(this);
	}
}

void FTedsSceneOutlinerWorldFilter::BuildWorldFilter()
{
	if (TedsOutlinerImpl.IsValid())
	{
		// Store a temporary World Ptr so we can check if the newly chosen world is the same as
		// the previous, if so, we don't have to regenerate anything since nothing changed
		TWeakObjectPtr<UWorld> TempWorld;
		// This function can eventually accept a manually selected UserChosenWorld as well when this is added to options
		SceneOutliner::FSceneOutlinerHelpers::ChooseRepresentingWorld(TempWorld, SpecifiedWorldToDisplay);
		if (TempWorld.IsValid() && TempWorld != RepresentingWorld)
		{
			RepresentingWorld = TempWorld;

			if (const TSharedPtr<FTedsOutlinerImpl> TedsOutlinerImplPin = TedsOutlinerImpl.Pin())
			{
				// Perform a FullRefresh here since the Outliner does this when Filters change but we have to do it manually 
				// since this filter isn't managed by the FilterBar.
				TedsOutlinerImplPin->FullRefresh();
			}
		}
	}
}

void FTedsSceneOutlinerWorldFilter::QueryFunction(TQueryContext<RowBatchInfo> Context, TResult<bool>& Result, TConstBatch<FTypedElementWorldColumn> WorldColumns)
{
	// We always want this to be valid, so if not, find a new world to filter for
	if (!RepresentingWorld.IsValid())
	{
		BuildWorldFilter();
	}
	
	Context.ForEachRow([this, &Result](const FTypedElementWorldColumn& WorldColumn)
		  {
			  if (WorldColumn.World.IsValid() && RepresentingWorld.IsValid())
			  {
				  Result.Add(WorldColumn.World.Get() == RepresentingWorld.Get());
			  }
			  else
			  {
				  Result.Add(false);
			  }
		  }, WorldColumns);
}
} // namespace UE::Editor::Outliner

IMPLEMENT_MODULE(UE::Editor::Outliner::FTedsOutlinerModule, TedsOutliner);

#undef LOCTEXT_NAMESPACE // TedsOutlinerModule
