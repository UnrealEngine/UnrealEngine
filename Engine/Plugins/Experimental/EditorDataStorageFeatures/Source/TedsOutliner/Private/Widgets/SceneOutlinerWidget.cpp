// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SceneOutlinerWidget.h"

#include "Columns/SceneOutlinerColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "ILevelEditor.h"
#include "LevelEditor.h"
#include "LevelEditorContextMenu.h"
#include "LevelEditorMenuContext.h"
#include "Modules/ModuleManager.h"
#include "TedsOutlinerHelpers.h"
#include "TedsOutlinerModule.h"
#include "TedsOutlinerImpl.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Factories/TedsEditorHierarchyFactory.h"

#define LOCTEXT_NAMESPACE "SceneOutlinerWidget"

static FName LevelEditorModuleName = "LevelEditor";
static FName SceneOutlinerModuleName = "SceneOutliner";
static FName TedsOutlinerModuleName = "TEDSOutliner";

static bool bShowTedsOutlinerRowHandles = false;
// Cvar to add a column to show row handles for items in Teds Outliners
static FAutoConsoleVariableRef CVarShowRowHandlesOutliner(
TEXT("TEDS.UI.ShowTedsOutlinerRowHandles"),
bShowTedsOutlinerRowHandles,
TEXT("Add a column to show row handles in the TEDS Outliner (requires TEDS.UI.SetOutlinerPurpose!=BaseOutliner)"),
FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* /*CVar*/)
{
	UE::Editor::Outliner::Helpers::RefreshLevelEditorOutliners();
}));

void UTedsOutlinerWidgetFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;

	const IUiProvider::FPurposeInfo TEDSOutlinerPurpose = IUiProvider::FPurposeInfo(
		LevelEditorModuleName, SceneOutlinerModuleName, "TedsOutliner",
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("TEDSOutlinerPurpose", "Widget used to generate the TEDS ISceneOutliner widget."),
		IUiProvider::FPurposeInfo(LevelEditorModuleName, SceneOutlinerModuleName, "ActorOutliner").GeneratePurposeID());

	DataStorageUi.RegisterWidgetPurpose(TEDSOutlinerPurpose);
}

void UTedsOutlinerWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorageUi.RegisterWidgetFactory<FTedsSceneOutlinerWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo(LevelEditorModuleName, SceneOutlinerModuleName, "TedsOutliner").GeneratePurposeID()));
}

FTedsSceneOutlinerWidgetConstructor::FTedsSceneOutlinerWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FTedsSceneOutlinerWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Outliner;
	
	// Fallback to the main SceneOutliner Tab Id
	FName TabIdentifier = LevelEditorTabIds::LevelEditorSceneOutliner;
	const FMetaDataEntryView OutlinerIdMeta = Arguments.FindGeneric("OutlinerIdentifier");
	if(const FString* const* IdMetaData = OutlinerIdMeta.TryGetExact<const FString*>())
	{
		TabIdentifier = FName(**IdMetaData);
	}

	FSceneOutlinerInitializationOptions InitOptions;
	GetSceneOutlinerInitializationOptions(TabIdentifier, InitOptions);

	FTedsOutlinerParams Params(nullptr);
	Params.QueryDescription = GetQueryDescription();
	Params.ColumnDescription = GetColumnDescription();
	GetFilters(DataStorage, Params.Filters);
	Params.bShowRowHandleColumn = ShowRowHandleColumn();
	Params.bForceShowParents = ForceShowParents();
	Params.bUseDefaultObservers = UseDefaultObservers();
	Params.bShowViewButton = ShowViewButton();
	Params.HierarchyData = GetHierarchyData(DataStorage);
	Params.SelectionSet = GetSelectionSet();

	const FTedsOutlinerModule& TedsOutlinerModule = FModuleManager::Get().LoadModuleChecked<FTedsOutlinerModule>(TedsOutlinerModuleName);
	TSharedRef<ISceneOutliner> Outliner = TedsOutlinerModule.CreateTedsOutliner(InitOptions, Params);
	DataStorage->AddColumn(WidgetRow, FSceneOutlinerColumn { .Outliner = Outliner });
	
	return Outliner;
}

void FTedsSceneOutlinerWidgetConstructor::GetSceneOutlinerInitializationOptions(FName TabIdentifier, FSceneOutlinerInitializationOptions& InitOptions)
{
	GetLevelEditorSceneOutlinerInitOptions(TabIdentifier, InitOptions);
	
	InitOptions.FilterBarOptions.bUseSharedSettings = true;
	InitOptions.FilterBarOptions.bHasFilterBar = true;
	InitOptions.bShowTransient = true;

	// Similar to what is done in SLevelEditor::CreateSceneOutliner, bind a callback that adjusts 
	//  the context menu to have all the level editor context menu sections.
	TWeakPtr<ILevelEditor> WeakLevelEditor;
	if (const FLevelEditorModule* const LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(LevelEditorModuleName))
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
}

UE::Editor::DataStorage::FQueryDescription FTedsSceneOutlinerWidgetConstructor::GetQueryDescription() const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	return Select()
		.Where()
			.All<FTypedElementUObjectColumn, FTypedElementLabelColumn, FTypedElementWorldColumn>()
			.None<FHideRowFromUITag>()
		.Compile();
}

UE::Editor::Outliner::FTedsOutlinerColumnDescription FTedsSceneOutlinerWidgetConstructor::GetColumnDescription() const
{
	using namespace UE::Editor::Outliner;
	
	FTedsOutlinerModule& TedsOutlinerModule = FModuleManager::Get().LoadModuleChecked<FTedsOutlinerModule>(TedsOutlinerModuleName);
	return TedsOutlinerModule.GetLevelEditorTedsOutlinerColumnDescription();
}

void FTedsSceneOutlinerWidgetConstructor::GetFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TArray<TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const
{
	using namespace UE::Editor::Outliner;
	
	Filters.Add(MakeShared<FTedsOutlinerFilter>(AActor::StaticClass()));
	Filters.Add(MakeShared<FTedsSceneOutlinerWorldFilter>(TEXT("WorldFilter")));
	
	AddFavoriteFilters(DataStorage, Filters);
}

bool FTedsSceneOutlinerWidgetConstructor::ShowRowHandleColumn() const
{
	return bShowTedsOutlinerRowHandles;
}

bool FTedsSceneOutlinerWidgetConstructor::ForceShowParents() const
{
	return true;
}

bool FTedsSceneOutlinerWidgetConstructor::UseDefaultObservers() const
{
	return true;
}

bool FTedsSceneOutlinerWidgetConstructor::ShowViewButton() const
{
	return true;
}

TSharedPtr<UE::Editor::Outliner::ITedsOutlinerHierarchyDataInterface> FTedsSceneOutlinerWidgetConstructor::GetHierarchyData(UE::Editor::DataStorage::ICoreProvider* DataStorage) const
{
	using namespace UE::Editor::Outliner;
	
	const TArray<FHierarchyHandle> Hierarchies{
		DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		};
	
	return MakeShared<FTedsOutlinerMultiHierarchyInterface>(MakeShared<FHierarchyViewerMultiData>(*DataStorage, Hierarchies));
}

UTypedElementSelectionSet* FTedsSceneOutlinerWidgetConstructor::GetSelectionSet() const
{
	TWeakPtr<ILevelEditor> LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(LevelEditorModuleName).GetLevelEditorInstance();
	if (TSharedPtr<ILevelEditor> LevelEditorPinned = LevelEditor.Pin())
	{
		return LevelEditorPinned->GetMutableElementSelectionSet();
	}
	return nullptr;
}

void FTedsSceneOutlinerWidgetConstructor::GetLevelEditorSceneOutlinerInitOptions(FName TabIdentifier, FSceneOutlinerInitializationOptions& OutInitOptions) const
{
	TWeakPtr<ILevelEditor> LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(LevelEditorModuleName).GetLevelEditorInstance();
	if (TSharedPtr<ILevelEditor> LevelEditorPinned = LevelEditor.Pin())
	{
		LevelEditorPinned->GetSceneOutlinerInitializationOptions(TabIdentifier, OutInitOptions);
	}
}

void FTedsSceneOutlinerWidgetConstructor::AddFavoriteFilters(UE::Editor::DataStorage::ICoreProvider* DataStorage, TArray<TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	const TSharedRef<FFilterCategory> FavoriteFiltersCategory = MakeShared<FFilterCategory>(LOCTEXT("FavoriteFilters", "Favorites"), LOCTEXT("FavoriteFiltersTooltip", "Filter by Favorite state"));

	// Create the filter
	Filters.Add(MakeShared<UE::Editor::Outliner::FTedsOutlinerFilter>(
		"FilterByFavorites",
		LOCTEXT("FavoriteFilterDisplayName", "Favorite"),
		LOCTEXT("FavoriteFilterDisplayNameToolTip", "Filter by Favorites"),
		FName("Icons.Star"),
		FavoriteFiltersCategory,
		DataStorage->RegisterQuery(
			Select()
			.Where()
			.All<FFavoriteTag>()
			.Compile())
		));
}

#undef LOCTEXT_NAMESPACE