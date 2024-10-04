// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyTableEditorToolkit.h"
#include "Widgets/Docking/SDockTab.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "TedsOutlinerModule.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "SceneOutlinerPublicTypes.h"
#include "TedsOutlinerMode.h"
#include "ReferenceSkeleton.h"
#include "Animation/Skeleton.h"
#include "HierarchyTable/Columns/OverrideColumn.h"
#include "HierarchyTableType.h"
#include "ToolMenus.h"
#include "Framework/Application/SlateApplication.h"
#include "HierarchyTableEditorModule.h"
#include "Widgets/Input/STextEntryPopup.h"
#include "PersonaModule.h"
#include "TedsOutlinerItem.h"

#define LOCTEXT_NAMESPACE "HierarchyTableEditorToolkit"

void FHierarchyTableEditorToolkit::InitEditor(const TArray<UObject*>& InObjects)
{
	HierarchyTable = Cast<UHierarchyTable>(InObjects[0]);

	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("HierarchyTableEditorLayout")
		->AddArea
		(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.7f)
				->AddTab("HierarchyTableEditorTableTab", ETabState::OpenedTab)
			)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.3f)
				->AddTab("HierarchyTableEditorDetailsTab", ETabState::OpenedTab)
			)
		);

	FAssetEditorToolkit::InitAssetEditor(EToolkitMode::Standalone, {}, "HierarchyTableEditor", Layout, true, true, InObjects);

	ExtendToolbar();
}

void FHierarchyTableEditorToolkit::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("HierarchyTableEditor", "Hierarchy Table Editor"));

	InTabManager->RegisterTabSpawner("HierarchyTableEditorTableTab", FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
		{
			return SNew(SDockTab)
				[
					CreateTedsOutliner()
				];
		}))
		.SetDisplayName(LOCTEXT("HierarchyTable", "Hierarchy Table"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());


	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObjects(TArray<UObject*>{ HierarchyTable });
	InTabManager->RegisterTabSpawner("HierarchyTableEditorDetailsTab", FOnSpawnTab::CreateLambda([=](const FSpawnTabArgs&)
		{
			return SNew(SDockTab)
				[
					DetailsView
				];
		}))
		.SetDisplayName(INVTEXT("Details"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());
}

void FHierarchyTableEditorToolkit::OnClose()
{
	using namespace UE::Editor::DataStorage;
	IEditorDataStorageProvider* DSI = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);

	for (const TTuple<int32, RowHandle>& Row : EntryIndexToHandleMap)
	{
		DSI->RemoveRow(Row.Value);
	}
	
	HierarchyTable->UnregisterOnEntryAdded(OnEntryAddedHandle);
}

void FHierarchyTableEditorToolkit::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
	InTabManager->UnregisterTabSpawner("HierarchyTableEditorTableTab");
	InTabManager->UnregisterTabSpawner("HierarchyTableEditorDetailsTab");
}

TSharedRef<SWidget> FHierarchyTableEditorToolkit::CreateTedsOutliner()
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::Outliner;

	if (!AreEditorDataStorageFeaturesEnabled())
	{
		return SNew(STextBlock)
			.Text(INVTEXT("You need to enable the Typed Element Data Storage plugin to see the table viewer!"));
	}

	if (!ensure(HierarchyTable->ElementType))
	{
		return SNullWidget::NullWidget;
	}

	FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::GetModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
	const UHierarchyTable_ElementTypeHandler* Handler = HierarchyTableModule.FindElementHandler(HierarchyTable->ElementType);
	if (!ensureMsgf(Handler, TEXT("Could not find handler for %s, have you forgotten to register it?"), *HierarchyTable->ElementType->GetName()))
	{
		return SNullWidget::NullWidget;
	}

	TArray<UScriptStruct*> HierarchyTableTypeColumns = Handler->GetColumns();
	HierarchyTableTypeColumns.Add(FTypedElementOverrideColumn::StaticStruct());

	FQueryDescription ColumnQueryDescription =
		Select()
			.ReadOnly(HierarchyTableTypeColumns)
		.Compile();

	InitialColumnQuery = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName)->RegisterQuery(MoveTemp(ColumnQueryDescription));

	FSceneOutlinerInitializationOptions InitOptions;
	InitOptions.bShowHeaderRow = true;
	InitOptions.FilterBarOptions.bHasFilterBar = true;
	InitOptions.OutlinerIdentifier = "HierarchyTableTedsOutliner";

	FTedsOutlinerParams Params(nullptr);
	{
		FQueryDescription RowQueryDescription =
			Select()
			.Where()
			.All<FTypedElementOverrideColumn>()
			.Compile();

		Params.QueryDescription = RowQueryDescription;
		Params.CellWidgetPurposes = TArray<FName>{ TEXT("General.Cell") };
		Params.HierarchyData = FTedsOutlinerHierarchyData::GetDefaultHierarchyData();
		Params.bShowRowHandleColumn = false;
	}

	FTedsOutlinerModule& TedsOutlinerModule = FModuleManager::GetModuleChecked<FTedsOutlinerModule>("TedsOutliner");

	IEditorDataStorageProvider* DSI = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);
	static TableHandle Table = DSI->FindTable(FName("Editor_HierarchyTableTable"));
	
	TArray<UScriptStruct*> BaseHierarchyTableTypeColumns = Handler->GetColumns();

	for (int32 EntryIndex = 0; EntryIndex < HierarchyTable->GetTableData().Num(); ++EntryIndex)
	{
		const FHierarchyTableEntryData* const Entry = HierarchyTable->GetTableEntry(EntryIndex);

		RowHandle Row = DSI->AddRow(Table);

		FTypedElementOverrideColumn OverrideEntry;
		OverrideEntry.OwnerEntryIndex = EntryIndex;
		OverrideEntry.OwnerTable = HierarchyTable;
		DSI->AddColumn(Row, MoveTemp(OverrideEntry));

		DSI->AddColumn<FTypedElementLabelColumn>(Row, { .Label = Entry->Identifier.ToString() });

		RowHandle* ParentRow = EntryIndexToHandleMap.Find(Entry->Parent);
		if (ParentRow)
		{
			DSI->AddColumn<FTableRowParentColumn>(Row, { .Parent = *ParentRow });
		}

		for (const UScriptStruct* Column : BaseHierarchyTableTypeColumns)
		{
			DSI->AddColumn(Row, Column);
		}

		EntryIndexToHandleMap.Add(EntryIndex, Row);
	}

	TSharedRef<ISceneOutliner> TedsOutliner = TedsOutlinerModule.CreateTedsOutliner(InitOptions, Params, InitialColumnQuery);
	TedsOutlinerPtr = TedsOutliner;

	OnEntryAddedHandle = HierarchyTable->RegisterOnEntryAdded(UHierarchyTable::FOnEntryAdded::FDelegate::CreateRaw(this, &FHierarchyTableEditorToolkit::HandleOnEntryAdded));

	return TedsOutliner;
}

void FHierarchyTableEditorToolkit::ExtendToolbar()
{
	FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::GetModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
	const UHierarchyTable_TableTypeHandler* Handler = HierarchyTableModule.FindTableHandler(HierarchyTable->TableMetadata.GetScriptStruct());
	if (!ensure(Handler))
	{
		return;
	}

	FToolMenuOwnerScoped OwnerScoped(this);

	FName ParentName;
	static const FName MenuName = GetToolMenuToolbarName(ParentName);

	UToolMenu* ToolMenu = UToolMenus::Get()->ExtendMenu(MenuName);
	Handler->ExtendToolbar(ToolMenu, HierarchyTable, this);
}

int32 FHierarchyTableEditorToolkit::GetSelectedEntryIndex() const
{
	using namespace UE::Editor::DataStorage;
	IEditorDataStorageProvider* DSI = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);
	
	TArray<FSceneOutlinerTreeItemPtr> Selection = TedsOutlinerPtr->GetTree().GetSelectedItems();
	if (Selection.Num() > 0)
	{
		const UE::Editor::Outliner::FTedsOutlinerTreeItem* TedsItem = Selection[0]->CastTo<UE::Editor::Outliner::FTedsOutlinerTreeItem>();
		const UE::Editor::DataStorage::RowHandle ParentRowHandle = TedsItem->GetRowHandle();

		const FTypedElementOverrideColumn* OverrideColumn = DSI->GetColumn<FTypedElementOverrideColumn>(ParentRowHandle);
		return OverrideColumn->OwnerEntryIndex;
	}

	return INDEX_NONE;
}

void FHierarchyTableEditorToolkit::HandleOnEntryAdded(const int32 EntryIndex)
{
	const FHierarchyTableEntryData* const EntryData = HierarchyTable->GetTableEntry(EntryIndex);

	using namespace UE::Editor::DataStorage;
	IEditorDataStorageProvider* DSI = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);
	static TableHandle Table = DSI->FindTable(FName("Editor_HierarchyTableTable"));

	FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::GetModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
	const UHierarchyTable_ElementTypeHandler* ElementHandler = HierarchyTableModule.FindElementHandler(HierarchyTable->ElementType);
	if (!ensure(ElementHandler))
	{
		return;
	}
	
	const RowHandle Row = DSI->AddRow(Table);
	{
		FTypedElementOverrideColumn OverrideEntry;
		OverrideEntry.OwnerEntryIndex = EntryIndex;
		OverrideEntry.OwnerTable = HierarchyTable;
		DSI->AddColumn(Row, MoveTemp(OverrideEntry));
	}

	// Ideally would read the label directly from the HT entry struct instead of storing it itself
	// but this is a built-in TEDS column type that is used the the tabel viewer widget.
	DSI->AddColumn<FTypedElementLabelColumn>(Row, { .Label = EntryData->Identifier.ToString() });

	const RowHandle* ParentRow = EntryIndexToHandleMap.Find(EntryData->Parent);
	if (ParentRow)
	{
		DSI->AddColumn<FTableRowParentColumn>(Row, { .Parent = *ParentRow });
	}

	for (const UScriptStruct* Column : ElementHandler->GetColumns())
	{
		DSI->AddColumn(Row, Column);
	}

	EntryIndexToHandleMap.Add(EntryIndex, Row);
}

#undef LOCTEXT_NAMESPACE