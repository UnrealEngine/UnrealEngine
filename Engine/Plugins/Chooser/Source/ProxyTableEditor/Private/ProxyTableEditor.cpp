// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProxyTableEditor.h"

#include "AssetViewUtils.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "PropertyEditorModule.h"
#include "IDetailsView.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SComboButton.h"
#include "SAssetDropTarget.h"
#include "SClassViewer.h"
#include "SourceCodeNavigation.h"
#include "ProxyTable.h"
#include "ClassViewerFilter.h"
#include "DetailLayoutBuilder.h"
#include "IPropertyAccessEditor.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "GraphEditorSettings.h"
#include "IDetailCustomization.h"
#include "ObjectChooserClassFilter.h"
#include "ScopedTransaction.h"
#include "ObjectChooserWidgetFactories.h"
#include "IObjectChooser.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Colors/SColorBlock.h"
#include "PropertyCustomizationHelpers.h"
#include "ProxyTableEditorCommands.h"
#include "LookupProxy.h"
#include "SPropertyAccessChainWidget.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "ToolMenus.h"
#include "UnrealExporter.h"
#include "Exporters/Exporter.h"
#include "Factories.h"
#include "Misc/StringOutputDevice.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Framework/Commands/GenericCommands.h"
#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"
#include "AssetBrowserFilter.h"
#include "Editor/AssetReferenceFilter.h"
#include "Chooser.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Internationalization/Text.h"
#include "ObjectChooser_Asset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ProxyTableEditor)

bool UProxyRowDetails::ResultAssetFilter(const FAssetData& AssetData)
{
	// Mirrors UChooserRowDetails::ResultAssetFilter — invoked by the property editor on the
	// outer object when rendering asset pickers inside FAssetChooser / FSoftAssetChooser
	// values. Filter to the type declared by the row's UProxyAsset when available so the
	// picker doesn't surface every asset in the project.
	if (ProxyTable && ProxyTable->Entries.IsValidIndex(Row))
	{
		if (const UProxyAsset* ProxyAsset = ProxyTable->Entries[Row].Proxy)
		{
			if (const UClass* RequiredClass = ProxyAsset->Type)
			{
				return AssetData.IsInstanceOf(RequiredClass);
			}
		}
	}
	return true;
}

#define LOCTEXT_NAMESPACE "ProxyTableEditor"

namespace UE::ProxyTableEditor
{

const FName FProxyTableEditor::ToolkitFName( TEXT( "GenericAssetEditor" ) );
const FName FProxyTableEditor::PropertiesTabId( TEXT( "ProxyEditor_Properties" ) );
const FName FProxyTableEditor::TableTabId( TEXT( "ProxyEditor_Table" ) );
const FName FProxyTableEditor::AssetBrowserTabId( TEXT( "ProxyEditor_AssetBrowser" ) );
	

class FProxyRowDetails : public IDetailCustomization
{
public:
	FProxyRowDetails()
	{
	}

	virtual ~FProxyRowDetails() override
	{
	}


	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShareable( new FProxyRowDetails() );
	}

	// IDetailCustomization interface
	virtual void CustomizeDetails(class IDetailLayoutBuilder& DetailBuilder) override;
};

// The visible details are driven by UProxyRowDetails::Properties (the property bag, populated
// in FProxyTableEditor::RefreshRowSelectionDetails). This customization only hides the bookkeeping
// fields so they don't appear in the panel.
void FProxyRowDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TSharedPtr<IPropertyHandle> ProxyTableProperty = DetailBuilder.GetProperty("ProxyTable", UProxyRowDetails::StaticClass());
	DetailBuilder.HideProperty(ProxyTableProperty);
}
	
void FProxyTableEditor::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu_GenericAssetEditor", "Asset Editor"));

	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner( PropertiesTabId, FOnSpawnTab::CreateSP(this, &FProxyTableEditor::SpawnPropertiesTab) )
		.SetDisplayName( LOCTEXT("PropertiesTab", "Details") )
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon("EditorStyle", "LevelEditor.Tabs.Details"));
	
	InTabManager->RegisterTabSpawner( TableTabId, FOnSpawnTab::CreateSP(this, &FProxyTableEditor::SpawnTableTab) )
		.SetDisplayName( LOCTEXT("TableTab", "Proxy Table") )
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon("EditorStyle", "LevelEditor.Tabs.Details"));

	InTabManager->RegisterTabSpawner( AssetBrowserTabId, FOnSpawnTab::CreateSP(this, &FProxyTableEditor::SpawnAssetBrowserTab) )
		.SetDisplayName( LOCTEXT("AssetBrowserTab", "Asset Browser") )
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ContentBrowser.AssetTreeFolderOpen"));
}

void FProxyTableEditor::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

	InTabManager->UnregisterTabSpawner( AssetBrowserTabId );
	InTabManager->UnregisterTabSpawner( TableTabId );
	InTabManager->UnregisterTabSpawner( PropertiesTabId );
}

const FName FProxyTableEditor::ProxyEditorAppIdentifier( TEXT( "ProxyEditorApp" ) );

FProxyTableEditor::~FProxyTableEditor()
{
	ClearSelectedRows();
	
	GEditor->GetEditorSubsystem<UImportSubsystem>()->OnAssetPostImport.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectTransacted.RemoveAll(this);
	
	DetailsView.Reset();
}

void FProxyTableEditor::RegisterToolbar()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	UToolMenu* ToolBar;
	FName ParentName;
	const FName MenuName = GetToolMenuToolbarName(ParentName);
	if (ToolMenus->IsMenuRegistered(MenuName))
	{
		ToolBar = ToolMenus->ExtendMenu(MenuName);
	}
	else
	{
		ToolBar = UToolMenus::Get()->RegisterMenu(MenuName, ParentName, EMultiBoxType::ToolBar);
	}

	const FProxyTableEditorCommands& Commands = FProxyTableEditorCommands::Get();
	FToolMenuInsert InsertAfterAssetSection("Asset", EToolMenuInsertType::After);
	{
		FToolMenuSection& Section = ToolBar->AddSection("Proxy Table", TAttribute<FText>(), InsertAfterAssetSection);
		Section.AddEntry(FToolMenuEntry::InitToolBarButton(
			Commands.EditTableSettings,
			TAttribute<FText>(),
			TAttribute<FText>(),
			FSlateIcon("EditorStyle", "FullBlueprintEditor.EditGlobalOptions")));
	}

}

void FProxyTableEditor::BindCommands()
{
	const FProxyTableEditorCommands& Commands = FProxyTableEditorCommands::Get();

	ToolkitCommands->MapAction(
		Commands.EditTableSettings,
		FExecuteAction::CreateSP(this, &FProxyTableEditor::SelectRootProperties));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Copy,
		FExecuteAction::CreateSP(this, &FProxyTableEditor::CopySelectedRows),
		FCanExecuteAction::CreateSP(this, &FProxyTableEditor::HasSelectedRows));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Paste,
		FExecuteAction::CreateSP(this, &FProxyTableEditor::PasteRows),
		FCanExecuteAction::CreateSP(this, &FProxyTableEditor::CanPasteRows));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &FProxyTableEditor::DeleteSelectedRows),
		FCanExecuteAction::CreateSP(this, &FProxyTableEditor::HasSelectedRows));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Cut,
		FExecuteAction::CreateSP(this, &FProxyTableEditor::CutSelectedRows),
		FCanExecuteAction::CreateSP(this, &FProxyTableEditor::HasSelectedRows));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Duplicate,
		FExecuteAction::CreateSP(this, &FProxyTableEditor::DuplicateSelectedRows),
		FCanExecuteAction::CreateSP(this, &FProxyTableEditor::HasSelectedRows));

	ToolkitCommands->MapAction(
		Commands.OverrideRow,
		FExecuteAction::CreateSP(this, &FProxyTableEditor::OverrideSelectedRows),
		FCanExecuteAction::CreateSP(this, &FProxyTableEditor::CanOverrideSelection));

	ToolkitCommands->MapAction(
		Commands.RemoveOverride,
		FExecuteAction::CreateSP(this, &FProxyTableEditor::RemoveOverrideOnSelectedRows),
		FCanExecuteAction::CreateSP(this, &FProxyTableEditor::CanRemoveOverrideSelection));
}

void FProxyTableEditor::InitEditor( const EToolkitMode::Type Mode, const TSharedPtr< class IToolkitHost >& InitToolkitHost, const TArray<UObject*>& ObjectsToEdit, FGetDetailsViewObjects GetDetailsViewObjects )
{
	EditingObjects = ObjectsToEdit;
	FCoreUObjectDelegates::OnObjectsReplaced.AddSP(this, &FProxyTableEditor::OnObjectsReplaced);
	FCoreUObjectDelegates::OnObjectTransacted.AddSP(this, &FProxyTableEditor::OnObjectTransacted);

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>( "PropertyEditor" );
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NotifyHook = this;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsView = PropertyEditorModule.CreateDetailView( DetailsViewArgs );
	// This is where we bumped layout version for this editor toolkit.
	const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout = FTabManager::NewLayout( "Standalone_ProxyTableEditor_Layout_v3" )
	->AddArea
	(
		FTabManager::NewPrimaryArea() ->SetOrientation(Orient_Vertical)
		->Split
		(
			FTabManager::NewSplitter()
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.7f)
				->AddTab( TableTabId, ETabState::OpenedTab )
			)
			->Split
			(
				// Right column: Properties on top, Asset Browser underneath.
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.3f)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab( PropertiesTabId, ETabState::OpenedTab )
				)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab( AssetBrowserTabId, ETabState::OpenedTab )
				)
			)
		)
	);

	const bool bCreateDefaultStandaloneMenu = true;
	const bool bCreateDefaultToolbar = true;
	FAssetEditorToolkit::InitAssetEditor( Mode, InitToolkitHost, FProxyTableEditor::ProxyEditorAppIdentifier, StandaloneDefaultLayout, bCreateDefaultStandaloneMenu, bCreateDefaultToolbar, ObjectsToEdit );

	BindCommands();
	RegenerateMenusAndToolbars();
	RegisterToolbar();

	SelectRootProperties();
}

FName FProxyTableEditor::GetToolkitFName() const
{
	return ToolkitFName;
}

FText FProxyTableEditor::GetBaseToolkitName() const
{
	return LOCTEXT("AppLabel", "Proxy Table Editor");
}

void FProxyTableEditor::PostUndo(bool bSuccess)
{
	// UpdateTableRows automatically snapshots and restores selection by GUID on rebuild.
	UpdateTableRows(/*bForceRebuild=*/true);
}

void FProxyTableEditor::PostRedo(bool bSuccess)
{
	UpdateTableRows(/*bForceRebuild=*/true);
}

	
void FProxyTableEditor::NotifyPreChange(FProperty* PropertyAboutToChange)
{
}

void FProxyTableEditor::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	// for all details panel changes, just refresh the table
	UpdateTableRows(/*bForceRebuild=*/true);

	// Rebuild the asset picker when any root property changes so filter modifications
	// (e.g. changing the Skeleton inside an AssetBrowserFilter entry) take effect immediately.
	if (AssetBrowserContainer.IsValid())
	{
		AssetBrowserContainer->SetContent(BuildAssetBrowserContent());
	}
}

	
FText FProxyTableEditor::GetToolkitName() const
{
	const auto& EditingObjs = GetEditingObjects();

	check( EditingObjs.Num() > 0 );

	FFormatNamedArguments Args;
	Args.Add( TEXT("ToolkitName"), GetBaseToolkitName() );

	if( EditingObjs.Num() == 1 )
	{
		const UObject* EditingObject = EditingObjs[ 0 ];
		return FText::FromString(EditingObject->GetName());
	}
	else
	{
		UClass* SharedBaseClass = nullptr;
		for( int32 x = 0; x < EditingObjs.Num(); ++x )
		{
			UObject* Obj = EditingObjs[ x ];
			check( Obj );

			UClass* ObjClass = Cast<UClass>(Obj);
			if (ObjClass == nullptr)
			{
				ObjClass = Obj->GetClass();
			}
			check( ObjClass );

			// Initialize with the class of the first object we encounter.
			if( SharedBaseClass == nullptr )
			{
				SharedBaseClass = ObjClass;
			}

			// If we've encountered an object that's not a subclass of the current best baseclass,
			// climb up a step in the class hierarchy.
			while( !ObjClass->IsChildOf( SharedBaseClass ) )
			{
				SharedBaseClass = SharedBaseClass->GetSuperClass();
			}
		}

		check(SharedBaseClass);

		Args.Add( TEXT("NumberOfObjects"), EditingObjs.Num() );
		Args.Add( TEXT("ClassName"), FText::FromString( SharedBaseClass->GetName() ) );
		return FText::Format( LOCTEXT("ToolkitTitle_EditingMultiple", "{NumberOfObjects} {ClassName} - {ToolkitName}"), Args );
	}
}

FText FProxyTableEditor::GetToolkitToolTipText() const
{
	const auto& EditingObjs = GetEditingObjects();

	check( EditingObjs.Num() > 0 );

	FFormatNamedArguments Args;
	Args.Add( TEXT("ToolkitName"), GetBaseToolkitName() );

	if( EditingObjs.Num() == 1 )
	{
		const UObject* EditingObject = EditingObjs[ 0 ];
		return FAssetEditorToolkit::GetToolTipTextForObject(EditingObject);
	}
	else
	{
		UClass* SharedBaseClass = nullptr;
		for( int32 x = 0; x < EditingObjs.Num(); ++x )
		{
			UObject* Obj = EditingObjs[ x ];
			check( Obj );

			UClass* ObjClass = Cast<UClass>(Obj);
			if (ObjClass == nullptr)
			{
				ObjClass = Obj->GetClass();
			}
			check( ObjClass );

			// Initialize with the class of the first object we encounter.
			if( SharedBaseClass == nullptr )
			{
				SharedBaseClass = ObjClass;
			}

			// If we've encountered an object that's not a subclass of the current best baseclass,
			// climb up a step in the class hierarchy.
			while( !ObjClass->IsChildOf( SharedBaseClass ) )
			{
				SharedBaseClass = SharedBaseClass->GetSuperClass();
			}
		}

		check(SharedBaseClass);

		Args.Add( TEXT("NumberOfObjects"), EditingObjs.Num() );
		Args.Add( TEXT("ClassName"), FText::FromString( SharedBaseClass->GetName() ) );
		return FText::Format( LOCTEXT("ToolkitTitle_EditingMultipleToolTip", "{NumberOfObjects} {ClassName} - {ToolkitName}"), Args );
	}
}

FLinearColor FProxyTableEditor::GetWorldCentricTabColorScale() const
{
	return FLinearColor( 0.5f, 0.0f, 0.0f, 0.5f );
}

void FProxyTableEditor::SetPropertyVisibilityDelegate(FIsPropertyVisible InVisibilityDelegate)
{
	DetailsView->SetIsPropertyVisibleDelegate(InVisibilityDelegate);
	DetailsView->ForceRefresh();
}

void FProxyTableEditor::SetPropertyEditingEnabledDelegate(FIsPropertyEditingEnabled InPropertyEditingDelegate)
{
	DetailsView->SetIsPropertyEditingEnabledDelegate(InPropertyEditingDelegate);
	DetailsView->ForceRefresh();
}

TSharedRef<SDockTab> FProxyTableEditor::SpawnPropertiesTab( const FSpawnTabArgs& Args )
{
	check( Args.GetTabId() == PropertiesTabId );

	return SNew(SDockTab)
		.Label( LOCTEXT("GenericDetailsTitle", "Details") )
		.TabColorScale( GetTabColorScale() )
		.OnCanCloseTab_Lambda([]() { return false; })
		[
			DetailsView.ToSharedRef()
		];
}

TSharedRef<SDockTab> FProxyTableEditor::SpawnAssetBrowserTab( const FSpawnTabArgs& Args )
{
	check( Args.GetTabId() == AssetBrowserTabId );

	// Container so NotifyPostChange can swap the asset picker out when Skeleton changes —
	// the picker itself doesn't have a stable "set filter" we can poke without recreating.
	SAssignNew(AssetBrowserContainer, SBox)
		[
			BuildAssetBrowserContent()
		];

	return SNew(SDockTab)
		.Label( LOCTEXT("AssetBrowserTitle", "Asset Browser") )
		.TabColorScale( GetTabColorScale() )
		[
			AssetBrowserContainer.ToSharedRef()
		];
}

TSharedRef<SWidget> FProxyTableEditor::BuildAssetBrowserContent()
{
	FAssetPickerConfig Config;
	Config.SelectionMode = ESelectionMode::Multi;
	Config.bAllowDragging = true;
	Config.bCanShowDevelopersFolder = true;
	Config.bAddFilterUI = true;
	Config.bAllowNullSelection = false;
	Config.bShowPathInColumnView = true;
	Config.bShowTypeInColumnView = true;
	Config.InitialAssetViewType = EAssetViewType::Column;
	Config.SaveSettingsName = TEXT("ProxyTableAssetBrowser");
	Config.Filter.bRecursiveClasses = true;

	// Populate class filters and per-asset filtering from all AssetBrowserFilters entries.
	UProxyTable* Table = GetProxyTable();
	if (Table)
	{
		for (const FInstancedStruct& FilterStruct : Table->AssetBrowserFilters)
		{
			if (const FAssetBrowserFilterBase* Filter = FilterStruct.GetPtr<FAssetBrowserFilterBase>())
			{
				Filter->GetAllowedClassPaths(Config.Filter.ClassPaths);
			}
		}
	}

	// Build asset reference filter to restrict the picker to assets referenceable
	// by the proxy table's plugin (based on the plugin dependency graph).
	TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter;
	if (Table)
	{
		FAssetReferenceFilterContext Context;
		Context.AddReferencingAsset(Table);
		AssetReferenceFilter = GEditor->MakeAssetReferenceFilter(Context);
	}

	TWeakObjectPtr<UProxyTable> WeakTable(Table);
	Config.OnShouldFilterAsset = FOnShouldFilterAsset::CreateLambda(
		[WeakTable, AssetReferenceFilter](const FAssetData& AssetData) -> bool
		{
			// Plugin dependency filter — hide assets the proxy table cannot reference.
			if (AssetReferenceFilter && !AssetReferenceFilter->PassesFilter(AssetData))
			{
				return true;
			}

			const UProxyTable* InnerTable = WeakTable.Get();
			if (!InnerTable)
			{
				return false;
			}
			for (const FInstancedStruct& FilterStruct : InnerTable->AssetBrowserFilters)
			{
				if (const FAssetBrowserFilterBase* Filter = FilterStruct.GetPtr<FAssetBrowserFilterBase>())
				{
					if (Filter->ShouldFilterAsset(AssetData))
					{
						return true;
					}
				}
			}
			return false;
		});

	// Double-click opens the asset in its native editor (Persona for an anim).
	Config.OnAssetDoubleClicked = FOnAssetDoubleClicked::CreateLambda(
		[](const FAssetData& AssetData)
		{
			if (UObject* Asset = AssetData.GetAsset())
			{
				GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Asset);
			}
		});

	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	return ContentBrowserModule.Get().CreateAssetPicker(Config);
}


class FProxyRowDragDropOp : public FDecoratedDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FProxyRowDragDropOp, FDecoratedDragDropOp)

	TWeakObjectPtr<UProxyTable> SourceTable;
	TArray<int32> SourceRowIndices;  // sorted ascending in source coordinates
	TArray<FProxyEntry> Entries;     // snapshot — used directly at drop time

	static TSharedRef<FProxyRowDragDropOp> New(UProxyTable* InSourceTable, TArray<int32> InSourceIndices, TArray<FProxyEntry> InEntries)
	{
		TSharedRef<FProxyRowDragDropOp> Operation = MakeShareable(new FProxyRowDragDropOp());
		Operation->SourceTable = InSourceTable;
		Operation->SourceRowIndices = MoveTemp(InSourceIndices);
		Operation->Entries = MoveTemp(InEntries);
		Operation->DefaultHoverText = Operation->Entries.Num() == 1
			? LOCTEXT("Proxy Row", "Proxy Row")
			: FText::Format(LOCTEXT("Proxy Rows Plural", "{0} Proxy Rows"), FText::AsNumber(Operation->Entries.Num()));
		Operation->CurrentHoverText = Operation->DefaultHoverText;
		Operation->Construct();
		return Operation;
	}
};

class SProxyRowHandle : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SProxyRowHandle)
	{}
	SLATE_ARGUMENT(FProxyTableEditor*, Editor)
	SLATE_ARGUMENT(TSharedPtr<FProxyTableEditor::FProxyTableRow>, Row)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ProxyEditor = InArgs._Editor;
		Row = InArgs._Row;

		ChildSlot
		[
			SNew(SBox).Padding(0.0f).HAlign(HAlign_Center).VAlign(VAlign_Center).WidthOverride(16.0f)
			[
				SNew(SImage).Image(FCoreStyle::Get().GetBrush("VerticalBoxDragIndicatorShort"))
			]
		];
	}

	FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton
			&& !MouseEvent.IsControlDown() && !MouseEvent.IsShiftDown())
		{
			// If the row isn't already selected, select it before arming the drag
			// so the user doesn't have to click twice.
			if (!ProxyEditor->IsRowSelected(Row))
			{
				ProxyEditor->SelectRow(Row);
			}
			return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
		}
		return SCompoundWidget::OnMouseButtonDown(MyGeometry, MouseEvent);
	}

	FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		UProxyTable* SourceTable = Row.IsValid() ? Row->ProxyTable.Get() : nullptr;
		if (!SourceTable)
		{
			return FReply::Unhandled();
		}

		// Drag the full multi-selection when the user grabs the handle of one of the
		// selected rows in the current table; otherwise drag just the clicked row
		// (covers cross-table copy from inherited rows).
		TArray<int32> Indices;
		if (SourceTable == ProxyEditor->GetProxyTable())
		{
			Indices = ProxyEditor->GetSelectedRowIndicesInCurrentTable();
		}
		if (Indices.IsEmpty() && SourceTable->Entries.IsValidIndex(Row->RowIndex))
		{
			Indices.Add(Row->RowIndex);
		}
		if (Indices.IsEmpty())
		{
			return FReply::Unhandled();
		}

		TArray<FProxyEntry> Snapshot;
		Snapshot.Reserve(Indices.Num());
		for (int32 Index : Indices)
		{
			Snapshot.Add(SourceTable->Entries[Index]);
		}

		TSharedRef<FProxyRowDragDropOp> DragDropOp = FProxyRowDragDropOp::New(SourceTable, MoveTemp(Indices), MoveTemp(Snapshot));
		return FReply::Handled().BeginDragDrop(DragDropOp);
	}

private:
	FProxyTableEditor* ProxyEditor = nullptr;
	TSharedPtr<FProxyTableEditor::FProxyTableRow> Row;
};


class SProxyTableRow : public SMultiColumnTableRow<TSharedPtr<FProxyTableEditor::FProxyTableRow>>
{
public:
	SLATE_BEGIN_ARGS(SProxyTableRow) {}
		/** The list item for this row */
		SLATE_ARGUMENT(TSharedPtr<FProxyTableEditor::FProxyTableRow>, Entry)
		SLATE_ARGUMENT(FProxyTableEditor*, Editor)
	SLATE_END_ARGS()

	static constexpr int SpecialIndex_AddRow = -1;
	static constexpr int SpecialIndex_InheritedFrom = -2;

	void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& OwnerTableView)
	{
		Row = Args._Entry;
		Editor = Args._Editor;

		SMultiColumnTableRow<TSharedPtr<FProxyTableEditor::FProxyTableRow>>::Construct(
			FSuperRowType::FArguments(),
			OwnerTableView
		);
	}

	// Wraps a cell with a consistent minimum height (so the row pitch doesn't jump when the
	// underlying Value widget switches between its read-only and editable variants on override
	// toggle) and a translucent green tint background on InheritedOverridden rows.
	//
	// Hit-test-invisible so clicks pass through to the underlying widget. SColorBlock's Size
	// is forced to zero so it contributes no desired height — only the SBox's MinDesiredHeight
	// drives the row pitch.
	TSharedRef<SWidget> WrapWithOverrideTint(TSharedRef<SWidget> CellContent) const
	{
		const bool bIsOverridden = Row.IsValid() && Row->Kind == FProxyTableEditor::ERowKind::InheritedOverridden;
		return SNew(SBox)
			.MinDesiredHeight(28.0f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot().Padding(0.0f)
				[
					SNew(SColorBlock)
					.Color(bIsOverridden
						? FLinearColor(0.05f, 0.9f, 0.0f, 0.28f)
						: FLinearColor::Transparent)
					.Size(FVector2D::ZeroVector)
					.Visibility(EVisibility::HitTestInvisible)
				]
				+ SOverlay::Slot().Padding(0.0f)
				[
					CellContent
				]
			];
	}

	TSharedRef<SWidget> GenerateHandleColumnWidget()
	{
		return WrapWithOverrideTint(SNew(SProxyRowHandle).Row(Row).Editor(Editor));
	}

	TSharedRef<SWidget> GenerateOverrideColumnWidget()
	{
		return WrapWithOverrideTint(
			SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(2))
				.Visibility_Lambda([this]()
				{
					return (Row.IsValid()
						&& (Row->Kind == FProxyTableEditor::ERowKind::InheritedReadOnly
						 || Row->Kind == FProxyTableEditor::ERowKind::InheritedOverridden))
						? EVisibility::Visible
						: EVisibility::Collapsed;
				})
				.ToolTipText_Lambda([this]()
				{
					return Row.IsValid() && Row->Kind == FProxyTableEditor::ERowKind::InheritedOverridden
						? LOCTEXT("RemoveOverrideTooltip", "Revert this row to its inherited value.")
						: LOCTEXT("OverrideTooltip", "Override this inherited row for local editing. The row stays in place — only its edit state changes.");
				})
				.OnClicked_Lambda([this]() -> FReply
				{
					if (!Row.IsValid())
					{
						return FReply::Handled();
					}
					// If the clicked row isn't already in the multi-selection, narrow selection
					// to just it before acting — matches "click a button to apply this here" muscle memory.
					if (!Editor->IsRowSelected(Row))
					{
						Editor->SelectRow(Row);
					}
					if (Row->Kind == FProxyTableEditor::ERowKind::InheritedReadOnly)
					{
						Editor->OverrideSelectedRows();
					}
					else if (Row->Kind == FProxyTableEditor::ERowKind::InheritedOverridden)
					{
						Editor->RemoveOverrideOnSelectedRows();
					}
					return FReply::Handled();
				})
				.Content()
				[
					SNew(SImage)
					.Image_Lambda([this]()
					{
						return Row.IsValid() && Row->Kind == FProxyTableEditor::ERowKind::InheritedOverridden
							? FAppStyle::Get().GetBrush("Icons.X")
							: FAppStyle::Get().GetBrush("Icons.Plus");
					})
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]);
	}

	TSharedRef<SWidget> GenerateValueColumnWidget()
	{
		UProxyTable* PT = Row->ProxyTable.Get();
		if (!PT || !PT->Entries.IsValidIndex(Row->RowIndex))
		{
			return SNullWidget::NullWidget;
		}

		UClass* ObjectType = nullptr;
		if (PT->Entries[Row->RowIndex].Proxy)
		{
			ObjectType = PT->Entries[Row->RowIndex].Proxy->Type;
		}
		// Value is editable on LocalAddition and InheritedOverridden — read-only only when
		// the row is a pure inherited slot.
		const bool bReadOnly = (Row->Kind == FProxyTableEditor::ERowKind::InheritedReadOnly);
		TSharedPtr<SWidget> ResultWidget = ChooserEditor::FObjectChooserWidgetFactories::CreateWidget( bReadOnly,
			PT, FObjectChooserBase::StaticStruct(),
			PT->Entries[Row->RowIndex].ValueStruct.GetMutableMemory(),
			PT->Entries[Row->RowIndex].ValueStruct.GetScriptStruct(),
			ObjectType,
			FOnStructPicked::CreateLambda([this](const UScriptStruct* ChosenStruct)
			{
				UProxyTable* InnerPT = Row->ProxyTable.Get();
				if (!InnerPT)
				{
					return;
				}
				{
					const FScopedTransaction Transaction(LOCTEXT("Change Value Type", "Change Value Type"));
					InnerPT->Modify(true);
					InnerPT->Entries[Row->RowIndex].ValueStruct.InitializeAs(ChosenStruct);
					InnerPT->PostEditChange();
				}
				ChooserEditor::FObjectChooserWidgetFactories::CreateWidget(false, InnerPT, FObjectChooserBase::StaticStruct(),
						InnerPT->Entries[Row->RowIndex].ValueStruct.GetMutableMemory(),
						InnerPT->Entries[Row->RowIndex].ValueStruct.GetScriptStruct(),
						InnerPT->Entries[Row->RowIndex].Proxy ? InnerPT->Entries[Row->RowIndex].Proxy->Type.Get() : UObject::StaticClass(),
						FOnStructPicked(), &CacheBorder);
			}),
			&CacheBorder
			);

		return WrapWithOverrideTint(
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				ResultWidget.ToSharedRef()
			]
			+ SOverlay::Slot().Padding(0.0f)
			[
				// Masks the red drag-over border that the inner asset reference widget
				// paints when it doesn't recognize the dragged asset as compatible.
				// Only visible while the cursor is in the "replace" zone of this row.
				SNew(SColorBlock)
				.Color(FLinearColor(0.05f, 0.9f, 0.0f, 0.4f))
				.Size(FVector2D::ZeroVector)
				.Visibility_Lambda([this]() { return bDropOn ? EVisibility::HitTestInvisible : EVisibility::Hidden; })
			]
			+ SOverlay::Slot().VAlign(VAlign_Bottom)
			[
				SNew(SSeparator).SeparatorImage(FCoreStyle::Get().GetBrush("FocusRectangle"))
				.Visibility_Lambda([this]() { return bDragActive && !bDropAbove ? EVisibility::Visible : EVisibility::Hidden; })
			]
			+ SOverlay::Slot().VAlign(VAlign_Top)
			[
				SNew(SSeparator).SeparatorImage(FCoreStyle::Get().GetBrush("FocusRectangle"))
				.Visibility_Lambda([this]() { return bDragActive && bDropAbove ? EVisibility::Visible : EVisibility::Hidden; })
			]);
	}

	TSharedRef<SWidget> GenerateOldKeyColumnWidget()
	{
		// Legacy FName key — only Local Additions can edit it. Overrides carry the
		// inherited identity by design (you Remove Override and add new instead).
		const bool bReadOnly = (Row->Kind != FProxyTableEditor::ERowKind::LocalAddition);
		return WrapWithOverrideTint(SNew(SEditableTextBox)
			.IsEnabled(!bReadOnly)
			.Text_Lambda([this]()
			{
				UProxyTable* PT = Row->ProxyTable.Get();
				return (PT && PT->Entries.Num() > Row->RowIndex) ? FText::FromName(PT->Entries[Row->RowIndex].Key) : FText();
			})
			.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type CommitType)
			{
				UProxyTable* PT = Row->ProxyTable.Get();
				if (PT && PT->Entries.Num() > Row->RowIndex)
				{
					const FScopedTransaction Transaction(LOCTEXT("Edit Proxy Key", "Edit Proxy Key"));
					PT->Modify(true);
					PT->Entries[Row->RowIndex].Key = FName(Text.ToString());
					PT->PostEditChange();
				}
			}));
	}

	TSharedRef<SWidget> GenerateCommentColumnWidget()
	{
		const bool bReadOnly = (Row->Kind == FProxyTableEditor::ERowKind::InheritedReadOnly);
		auto GetCommentText = [this]()
		{
			UProxyTable* PT = Row->ProxyTable.Get();
			return (PT && PT->Entries.IsValidIndex(Row->RowIndex)) ? FText::FromString(PT->Entries[Row->RowIndex].Comment) : FText();
		};

		return WrapWithOverrideTint(SNew(SEditableTextBox)
			.IsEnabled(!bReadOnly)
			.Text_Lambda(GetCommentText)
			.ToolTipText_Lambda(GetCommentText)
			.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type CommitType)
			{
				UProxyTable* PT = Row->ProxyTable.Get();
				if (PT && PT->Entries.IsValidIndex(Row->RowIndex))
				{
					const FScopedTransaction Transaction(LOCTEXT("EditProxyComment", "Edit Proxy Comment"));
					PT->Modify(true);
					PT->Entries[Row->RowIndex].Comment = Text.ToString();
					PT->PostEditChange();
				}
			}));
	}

	TSharedRef<SWidget> GenerateKeyColumnWidget()
	{
		// Proxy is the identity of the entry — locked on both InheritedReadOnly and
		// InheritedOverridden. Changing it on an override would silently re-classify the
		// row as a Local Addition; user must Remove Override first.
		const bool bReadOnly = (Row->Kind != FProxyTableEditor::ERowKind::LocalAddition);
		return WrapWithOverrideTint(SNew(SObjectPropertyEntryBox).IsEnabled(!bReadOnly)
			.AllowedClass(UProxyAsset::StaticClass())
			.ObjectPath_Lambda([this]()
			{
				UProxyTable* PT = Row->ProxyTable.Get();
				return (PT && PT->Entries.Num() > Row->RowIndex) ? PT->Entries[Row->RowIndex].Proxy.GetPath() : FString();
			})
			.OnObjectChanged_Lambda([this](const FAssetData& AssetData)
			{
				UProxyTable* PT = Row->ProxyTable.Get();
				if (PT && PT->Entries.Num() > Row->RowIndex)
				{
					const FScopedTransaction Transaction(LOCTEXT("Edit Proxy Asset", "Edit Proxy Asset"));
					PT->Modify(true);
					PT->Entries[Row->RowIndex].Proxy = Cast<UProxyAsset>(AssetData.GetAsset());
					PT->PostEditChange();

					// ideally just need to rebuild the widget for the "Value" to update the UObject type filtering.
					// For now just trigger a full refresh
					Editor->UpdateTableRows();
				}
			}));
	}

	/** Overridden from SMultiColumnTableRow.  Generates a widget for this column of the list view. */
	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		static FName Handles = "Handles";
		static FName Key = "Key";
		static FName OldKey = "OldKey";
		static FName Value = "Value";
		static FName OverrideCol = "Override";
		static FName CommentCol = "Comment";

		if (Row->RowIndex >= 0)
		{
			if (ColumnName == Handles)
			{
				return GenerateHandleColumnWidget();
			}
			else if (ColumnName == OverrideCol)
			{
				return GenerateOverrideColumnWidget();
			}
			else if (ColumnName == Value)
			{
				return GenerateValueColumnWidget();
			}
			else if (ColumnName == CommentCol)
			{
				return GenerateCommentColumnWidget();
			}
			else if (ColumnName == OldKey)
			{
				return GenerateOldKeyColumnWidget();
			}
			else if (ColumnName == Key)
			{
				return GenerateKeyColumnWidget();
			}
		}
		else if (Row->RowIndex == SpecialIndex_AddRow && ColumnName == Value)
		{
			return SNew(SOverlay)
				+ SOverlay::Slot()
				[
					Editor->GetCreateRowComboButton().ToSharedRef()
				]
				+ SOverlay::Slot().VAlign(VAlign_Top)
				[
					SNew(SSeparator).SeparatorImage(FCoreStyle::Get().GetBrush("FocusRectangle"))
					.Visibility_Lambda([this]() { return bDragActive ? EVisibility::Visible : EVisibility::Hidden; })
				];
		}

		return SNullWidget::NullWidget;
	}

	
	virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
	{
		if (Row->ProxyTable != Editor->GetProxyTable())
		{
			return;
		}
		const bool bIsRowDrag = DragDropEvent.GetOperationAs<FProxyRowDragDropOp>().IsValid();
		const TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
		const bool bIsAssetDrag = AssetOperation.IsValid() && AssetOperation->GetAssets().Num() > 0;
		if (bIsRowDrag || bIsAssetDrag)
		{
			bDragActive = true;
			bMultiAssetDrag = bIsAssetDrag && AssetOperation->GetAssets().Num() > 1;
			const float CenterY = MyGeometry.AbsolutePosition.Y + MyGeometry.Size.Y * 0.5f;
			bDropAbove = DragDropEvent.GetScreenSpacePosition().Y < CenterY;
		}
	}
	virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override
	{
		bDragActive = false;
		bDropOn = false;
		bMultiAssetDrag = false;
		if (TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>())
		{
			AssetOperation->ResetToDefaultToolTip();
		}
	}

	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
	{
		if (Row->ProxyTable != Editor->GetProxyTable())
		{
			return FReply::Unhandled();
		}
		const bool bIsRowDrag = DragDropEvent.GetOperationAs<FProxyRowDragDropOp>().IsValid();
		const TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
		const bool bIsAssetDrag = AssetOperation.IsValid() && AssetOperation->GetAssets().Num() > 0;
		if (!bIsRowDrag && !bIsAssetDrag)
		{
			return FReply::Unhandled();
		}

		const float TopY = MyGeometry.AbsolutePosition.Y;
		const float HeightY = MyGeometry.Size.Y;
		const float RelativeY = DragDropEvent.GetScreenSpacePosition().Y - TopY;

		// 3-zone hit-test for asset drags onto a writable data row: top 25% / middle 50% / bottom 25%.
		// Middle zone = "replace" semantics on drop. Row drags still use the 50/50 above/below split.
		// Multi-asset drags cannot replace (a row holds a single value), so the replace zone is
		// disabled and falls back to the 50/50 insert split.
		const bool bRowIsReplaceable = bIsAssetDrag
			&& !bMultiAssetDrag
			&& Row->RowIndex >= 0
			&& (Row->Kind == FProxyTableEditor::ERowKind::LocalAddition
			 || Row->Kind == FProxyTableEditor::ERowKind::InheritedOverridden);

		const bool bInReplaceZone = bIsAssetDrag
			&& Row->RowIndex >= 0
			&& (Row->Kind == FProxyTableEditor::ERowKind::LocalAddition
			 || Row->Kind == FProxyTableEditor::ERowKind::InheritedOverridden)
			&& RelativeY > HeightY * 0.25f && RelativeY < HeightY * 0.75f;

		if (bRowIsReplaceable && bInReplaceZone)
		{
			bDropOn = true;
			bDropAbove = false;
		}
		else
		{
			bDropOn = false;
			bDropAbove = RelativeY < HeightY * 0.5f;
		}

		// Replace the FAssetDragDropOp's default red "prohibited" decorator with a green-OK badge
		// describing the drop semantics. Multi-asset drags in the replace zone get a red badge
		// instead since a row can only hold one value.
		if (bIsAssetDrag)
		{
			if (bMultiAssetDrag && bInReplaceZone)
			{
				AssetOperation->SetToolTip(
					LOCTEXT("DropReplaceBlocked", "Cannot replace — multiple assets selected"),
					FAppStyle::GetBrush("Graph.ConnectorFeedback.Error"));
			}
			else
			{
				const FText Message = bDropOn
					? LOCTEXT("DropReplace", "Replace entry")
					: LOCTEXT("DropInsert", "Insert new entry");
				AssetOperation->SetToolTip(Message, FAppStyle::GetBrush("Graph.ConnectorFeedback.OK"));
			}
		}
		return FReply::Handled();
	}

	// Handles asset drops from the Asset Browser tab, Content Browser, or anywhere emitting FAssetDragDropOp.
	// Two modes depending on where the cursor landed when released:
	//  - bWasDropOn → REPLACE the target row's ValueStruct with FAssetChooser{Asset=first dropped asset}.
	//                 Any additional assets in the drag are inserted as new rows directly after.
	//  - !bWasDropOn → INSERT each dropped asset as a new FProxyEntry at the bDropAbove-resolved position.
	// New entries are Local Additions — no Proxy assigned; user wires it in afterward.
	FReply HandleAssetDrop(const TSharedPtr<FAssetDragDropOp>& AssetOperation, bool bWasDropOn)
	{
		const TArray<FAssetData>& Assets = AssetOperation->GetAssets();
		if (Assets.IsEmpty())
		{
			return FReply::Unhandled();
		}

		// Filter to assets that resolve (drag-drop sometimes carries stale entries).
		TArray<UObject*> ResolvedAssets;
		ResolvedAssets.Reserve(Assets.Num());
		for (const FAssetData& AssetData : Assets)
		{
			if (UObject* DroppedAsset = AssetData.GetAsset())
			{
				ResolvedAssets.Add(DroppedAsset);
			}
		}
		if (ResolvedAssets.IsEmpty())
		{
			return FReply::Unhandled();
		}

		UProxyTable* TargetTable = Editor->GetProxyTable();
		const bool bReplaceTargetRow = bWasDropOn
			&& Row->RowIndex >= 0
			&& TargetTable->Entries.IsValidIndex(Row->RowIndex)
			&& (Row->Kind == FProxyTableEditor::ERowKind::LocalAddition
			 || Row->Kind == FProxyTableEditor::ERowKind::InheritedOverridden);

		const FScopedTransaction Transaction(LOCTEXT("Drop Assets Onto Proxy Table", "Drop Assets Onto Proxy Table"));
		TargetTable->Modify(true);

		TArray<int32, TInlineAllocator<8>> TouchedIndices;

		int32 NextInsertIndex = INDEX_NONE;
		int32 FirstAssetCursor = 0;

		if (bReplaceTargetRow)
		{
			// Replace the existing entry's value in place. Always uses FAssetChooser (hard reference)
			// because the drag source is a resolved FAssetData — there is no way to infer whether
			// the user wanted a soft reference (FSoftAssetChooser) from a drag gesture alone.
			FProxyEntry& Existing = TargetTable->Entries[Row->RowIndex];
			if (ResolvedAssets[0]->IsA<UChooserTable>())
			{
				Existing.ValueStruct.InitializeAs(FEvaluateChooser::StaticStruct());
				Existing.ValueStruct.GetMutable<FEvaluateChooser>().Chooser = Cast<UChooserTable>(ResolvedAssets[0]);
			}
			else
			{
				Existing.ValueStruct.InitializeAs(FAssetChooser::StaticStruct());
				Existing.ValueStruct.GetMutable<FAssetChooser>().Asset = ResolvedAssets[0];
			}
			TouchedIndices.Add(Row->RowIndex);
			NextInsertIndex = Row->RowIndex + 1;
			FirstAssetCursor = 1; // first asset consumed by the replace
		}
		else
		{
			// Resolve the insert position (above/below this row, or end-of-table for special rows).
			int32 InsertIndex = Row->RowIndex;
			if (InsertIndex < 0)
			{
				InsertIndex = TargetTable->Entries.Num();
			}
			else if (!bDropAbove)
			{
				InsertIndex++;
			}
			NextInsertIndex = FMath::Clamp(InsertIndex, 0, TargetTable->Entries.Num());
		}

		// Insert any remaining assets sequentially at NextInsertIndex.
		for (int32 i = FirstAssetCursor; i < ResolvedAssets.Num(); ++i)
		{
			FProxyEntry NewEntry;
			if (ResolvedAssets[i]->IsA<UChooserTable>())
			{
				NewEntry.ValueStruct.InitializeAs(FEvaluateChooser::StaticStruct());
				NewEntry.ValueStruct.GetMutable<FEvaluateChooser>().Chooser = Cast<UChooserTable>(ResolvedAssets[i]);
			}
			else
			{
				NewEntry.ValueStruct.InitializeAs(FAssetChooser::StaticStruct());
				NewEntry.ValueStruct.GetMutable<FAssetChooser>().Asset = ResolvedAssets[i];
			}
			TargetTable->Entries.Insert(MoveTemp(NewEntry), NextInsertIndex);
			TouchedIndices.Add(NextInsertIndex);
			NextInsertIndex++;
		}

		TargetTable->PostEditChange();
		Editor->UpdateTableRows(/*bForceRebuild=*/true);
		Editor->SelectByOwnRowIndices(TouchedIndices);
		return FReply::Handled();
	}

	// Handles row drag-drop reordering (same-table move) and cross-table copy.
	FReply HandleRowDrop(const TSharedPtr<FProxyRowDragDropOp>& Operation)
	{
		UProxyTable* TargetTable = Editor->GetProxyTable();
		if (Row->ProxyTable != TargetTable)
		{
			return FReply::Unhandled();
		}

		UProxyTable* OpSourceTable = Operation->SourceTable.Get();
		if (!OpSourceTable)
		{
			return FReply::Unhandled();
		}

		// Target index in coordinates of TargetTable->Entries *before* any mutation.
		int32 TargetIndex = Row->RowIndex;
		if (TargetIndex < 0)
		{
			TargetIndex = TargetTable->Entries.Num();
		}
		else if (!bDropAbove)
		{
			TargetIndex++;
		}

		const int32 InsertCount = Operation->Entries.Num();

		if (OpSourceTable == TargetTable)
		{
			// same-table move: remove sources first (high-to-low so earlier indices stay valid),
			// then adjust the target to account for removals that were below it.
			const FScopedTransaction Transaction(LOCTEXT("Move Proxy Rows", "Move Proxy Rows"));
			TargetTable->Modify(true);

			TArray<int32> SortedDescending = Operation->SourceRowIndices;
			SortedDescending.Sort([](int32 A, int32 B){ return A > B; });
			for (int32 SourceIndex : SortedDescending)
			{
				if (TargetTable->Entries.IsValidIndex(SourceIndex))
				{
					TargetTable->Entries.RemoveAt(SourceIndex);
				}
			}

			int32 AdjustedTarget = TargetIndex;
			for (int32 SourceIndex : Operation->SourceRowIndices)
			{
				if (SourceIndex < TargetIndex)
				{
					AdjustedTarget--;
				}
			}
			AdjustedTarget = FMath::Clamp(AdjustedTarget, 0, TargetTable->Entries.Num());

			TargetTable->Entries.Insert(Operation->Entries, AdjustedTarget);
			Editor->UpdateTableRows(/*bForceRebuild=*/true);
			Editor->SelectInsertedRange(AdjustedTarget, InsertCount);
		}
		else
		{
			// cross-table copy (e.g. dragging from an inherited table into the editable one)
			const FScopedTransaction Transaction(LOCTEXT("Insert Proxy Rows", "Insert Proxy Rows"));
			TargetTable->Modify(true);

			const int32 ClampedTarget = FMath::Clamp(TargetIndex, 0, TargetTable->Entries.Num());
			TargetTable->Entries.Insert(Operation->Entries, ClampedTarget);
			Editor->UpdateTableRows(/*bForceRebuild=*/true);
			Editor->SelectInsertedRange(ClampedTarget, InsertCount);
		}

		return FReply::Handled();
	}

	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
	{
		const bool bWasDropOn = bDropOn;
		bDragActive = false;
		bDropOn = false;

		if (Row->ProxyTable != Editor->GetProxyTable())
		{
			return FReply::Unhandled();
		}

		if (TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>())
		{
			return HandleAssetDrop(AssetOperation, bWasDropOn);
		}

		TSharedPtr<FProxyRowDragDropOp> Operation = DragDropEvent.GetOperationAs<FProxyRowDragDropOp>();
		if (!Operation.IsValid() || Operation->Entries.IsEmpty())
		{
			return FReply::Unhandled();
		}

		return HandleRowDrop(Operation);
	}

private:
	TSharedPtr<FProxyTableEditor::FProxyTableRow> Row;
	FProxyTableEditor* Editor;
	TSharedPtr<SBorder> CacheBorder;
	bool bDragActive = false;
	bool bDropAbove = false;
	// True when an asset drag is hovering the middle-half "replace" zone of this row (only
	// meaningful when the drag op is an FAssetDragDropOp; row-move ops ignore it).
	bool bDropOn = false;
	// True when the current drag carries more than one asset (multi-select from the content browser).
	bool bMultiAssetDrag = false;
};


TSharedRef<ITableRow> FProxyTableEditor::GenerateTableRow(TSharedPtr<FProxyTableRow> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	if (InItem->RowIndex == SProxyTableRow::SpecialIndex_InheritedFrom)
	{
		return SNew(STableRow<TSharedRef<FProxyTableRow>>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(STextBlock)
					.Text(InItem->Children.Num() > 0 ?  LOCTEXT("Inherited from ", "Inherited from ") : LOCTEXT("No rows inherited from ", "No rows inherited from ") )
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SHyperlink)
					.Text_Lambda([InItem]()
					{
						UProxyTable* PT = InItem->ProxyTable.Get();
						return PT ? FText::FromString(PT->GetName()) : FText::GetEmpty();
					})
					.OnNavigate_Lambda([InItem]()
					{
						if (UProxyTable* PT = InItem->ProxyTable.Get())
						{
							AssetViewUtils::OpenEditorForAsset(PT);
						}
					})
			]
		];
	}
	else
	{
		return SNew(SProxyTableRow, OwnerTable)

			.Entry(InItem).Editor(this);
	}
}

void FProxyTableEditor::SelectRootProperties()
{
	if( DetailsView.IsValid() )
	{
		// Make sure details window is pointing to our object
		DetailsView->SetObjects( EditingObjects );
	}
}

class FProxyTableClipboardFactory : public FCustomizableTextObjectFactory
{
public:
	FProxyTableClipboardFactory()
		: FCustomizableTextObjectFactory(GWarn)
		, ClipboardContent(nullptr)
	{
	}

	UProxyTable* ClipboardContent;

protected:
	virtual bool CanCreateClass(UClass* InObjectClass, bool& bOmitSubObjs) const override
	{
		return InObjectClass->IsChildOf(UProxyTable::StaticClass());
	}

	virtual void ProcessConstructedObject(UObject* CreatedObject) override
	{
		if (CreatedObject->IsA<UProxyTable>())
		{
			ClipboardContent = CastChecked<UProxyTable>(CreatedObject);
		}
	}
};

bool FProxyTableEditor::HasSelectedRows() const
{
	// Hand-rolled early-out; called from Slate menu enable-state polling, so we avoid the
	// TArray allocation that GetSelectedRowIndicesInCurrentTable would incur per frame.
	if (EditingObjects.IsEmpty())
	{
		return false;
	}

	for (const TObjectPtr<UProxyRowDetails>& Selection : SelectedRows)
	{
		if (Selection && Selection->ProxyTable == EditingObjects[0]
			&& Selection->ProxyTable->Entries.IsValidIndex(Selection->Row))
		{
			return true;
		}
	}
	return false;
}

TArray<int32> FProxyTableEditor::GetSelectedRowIndicesInCurrentTable() const
{
	TArray<int32> RowIndices;
	if (EditingObjects.IsEmpty())
	{
		return RowIndices;
	}

	UProxyTable* Table = Cast<UProxyTable>(EditingObjects[0]);
	if (!Table)
	{
		return RowIndices;
	}

	RowIndices.Reserve(SelectedRows.Num());
	for (const TObjectPtr<UProxyRowDetails>& Selection : SelectedRows)
	{
		if (Selection && Selection->ProxyTable == Table
			&& Table->Entries.IsValidIndex(Selection->Row))
		{
			RowIndices.AddUnique(Selection->Row);
		}
	}
	RowIndices.Sort();
	return RowIndices;
}

void FProxyTableEditor::CopySelectedRows()
{
	UProxyTable* SourceTable = Cast<UProxyTable>(EditingObjects[0]);
	if (!SourceTable)
	{
		return;
	}

	const TArray<int32> RowIndices = GetSelectedRowIndicesInCurrentTable();
	if (RowIndices.IsEmpty())
	{
		return;
	}

	UProxyTable* CopyData = NewObject<UProxyTable>(GetTransientPackage());
	CopyData->Entries.Reserve(RowIndices.Num());
	for (int32 RowIndex : RowIndices)
	{
		CopyData->Entries.Add(SourceTable->Entries[RowIndex]);
	}

	UnMarkAllObjects(EObjectMark(OBJECTMARK_TagExp | OBJECTMARK_TagImp));

	FStringOutputDevice Archive;
	const FExportObjectInnerContext Context;
	UExporter::ExportToOutputDevice(&Context, CopyData, nullptr, Archive,
		TEXT("copy"), 0,
		PPF_ExportsNotFullyQualified | PPF_Copy | PPF_Delimited,
		false, CopyData->GetOuter());
	FPlatformApplicationMisc::ClipboardCopy(*Archive);
}

bool FProxyTableEditor::CanPasteRows() const
{
	FString ClipboardText;
	FPlatformApplicationMisc::ClipboardPaste(ClipboardText);

	// Avoid re-parsing the clipboard on every Slate tick — only update when the content changes.
	const uint32 NewHash = GetTypeHash(ClipboardText);
	if (NewHash == CachedClipboardHash)
	{
		return bCachedCanPaste;
	}
	CachedClipboardHash = NewHash;

	FProxyTableClipboardFactory Factory;
	bCachedCanPaste = Factory.CanCreateObjectsFromText(ClipboardText);
	return bCachedCanPaste;
}

void FProxyTableEditor::PasteRows()
{
	FString ClipboardText;
	FPlatformApplicationMisc::ClipboardPaste(ClipboardText);

	FProxyTableClipboardFactory Factory;
	if (!Factory.CanCreateObjectsFromText(ClipboardText))
	{
		return;
	}

	Factory.ProcessBuffer(GetTransientPackage(), RF_Transactional, ClipboardText);
	UProxyTable* PastedContent = Factory.ClipboardContent;
	if (!PastedContent || PastedContent->Entries.IsEmpty())
	{
		return;
	}

	UProxyTable* TargetTable = Cast<UProxyTable>(EditingObjects[0]);
	if (!TargetTable)
	{
		return;
	}

	// Insert after the last selected row, or at the end if nothing is selected.
	// Pasted entries carry the original UProxyAsset references (and thus GUIDs) from the
	// source. This is by design — the GUID is the Proxy asset's identity, not the entry's.
	const TArray<int32> SelectedIndices = GetSelectedRowIndicesInCurrentTable();
	const int32 InsertIndex = SelectedIndices.IsEmpty()
		? TargetTable->Entries.Num()
		: SelectedIndices.Last() + 1;

	const FScopedTransaction Transaction(LOCTEXT("Paste Proxy Rows", "Paste Proxy Rows"));
	TargetTable->Modify(true);
	const int32 PastedCount = PastedContent->Entries.Num();
	TargetTable->Entries.Insert(PastedContent->Entries, InsertIndex);
	TargetTable->PostEditChange();

	UpdateTableRows();
	SelectInsertedRange(InsertIndex, PastedCount);
}

void FProxyTableEditor::CutSelectedRows()
{
	const FScopedTransaction Transaction(LOCTEXT("Cut Proxy Rows", "Cut Proxy Rows"));
	CopySelectedRows();
	DeleteSelectedRowsInternal();
}

void FProxyTableEditor::DuplicateSelectedRows()
{
	UProxyTable* Table = Cast<UProxyTable>(EditingObjects[0]);
	if (!Table)
	{
		return;
	}

	const TArray<int32> RowIndices = GetSelectedRowIndicesInCurrentTable();
	if (RowIndices.IsEmpty())
	{
		return;
	}

	// Snapshot entries before insertion (insertion would shift later indices).
	// Note: duplicated entries share the same UProxyAsset reference (and therefore GUID)
	// as the originals. The GUID is the Proxy asset's identity — the user is expected to
	// reassign the Proxy on the duplicate. Two entries with the same GUID in one table
	// is harmless in the editor but means the second is unreachable at runtime.
	TArray<FProxyEntry> EntriesToInsert;
	EntriesToInsert.Reserve(RowIndices.Num());
	for (int32 RowIndex : RowIndices)
	{
		EntriesToInsert.Add(Table->Entries[RowIndex]);
	}

	const int32 InsertIndex = RowIndices.Last() + 1;

	const FScopedTransaction Transaction(LOCTEXT("Duplicate Proxy Rows", "Duplicate Proxy Rows"));
	Table->Modify(true);
	const int32 DuplicatedCount = EntriesToInsert.Num();
	Table->Entries.Insert(EntriesToInsert, InsertIndex);
	Table->PostEditChange();

	UpdateTableRows();
	SelectInsertedRange(InsertIndex, DuplicatedCount);
}

void FProxyTableEditor::OverrideSelectedRows()
{
	if (!TableView.IsValid())
	{
		return;
	}

	UProxyTable* EditingTable = Cast<UProxyTable>(EditingObjects[0]);
	if (!EditingTable)
	{
		return;
	}

	TArray<TSharedPtr<FProxyTableRow>> Selected;
	TableView->GetSelectedItems(Selected);

	// Snapshot the inherited FProxyEntry values to copy before any mutation, so RowIndex
	// references stay valid throughout the loop.
	TArray<FProxyEntry> EntriesToAppend;
	TArray<FGuid> NewlyOverriddenGuids;
	for (const TSharedPtr<FProxyTableRow>& SelectedRow : Selected)
	{
		if (!SelectedRow.IsValid() || SelectedRow->Kind != ERowKind::InheritedReadOnly)
		{
			continue;
		}
		UProxyTable* InheritedTable = SelectedRow->ProxyTable.Get();
		if (!InheritedTable || !InheritedTable->Entries.IsValidIndex(SelectedRow->RowIndex))
		{
			continue;
		}
		EntriesToAppend.Add(InheritedTable->Entries[SelectedRow->RowIndex]);
		NewlyOverriddenGuids.AddUnique(InheritedTable->Entries[SelectedRow->RowIndex].GetGuid());
	}

	if (EntriesToAppend.IsEmpty())
	{
		return;
	}

	{
		const FScopedTransaction Transaction(LOCTEXT("Override Proxy Rows", "Override Proxy Rows"));
		EditingTable->Modify(true);
		EditingTable->Entries.Append(MoveTemp(EntriesToAppend));
		EditingTable->PostEditChange();
	}

	UpdateTableRows();
	SelectByGuids(NewlyOverriddenGuids);
}

void FProxyTableEditor::RemoveOverrideOnSelectedRows()
{
	if (!TableView.IsValid())
	{
		return;
	}

	UProxyTable* EditingTable = Cast<UProxyTable>(EditingObjects[0]);
	if (!EditingTable)
	{
		return;
	}

	TArray<TSharedPtr<FProxyTableRow>> Selected;
	TableView->GetSelectedItems(Selected);

	// Collect the GUIDs to revert. For InheritedOverridden rows, the row points at the Own override
	// entry; its GUID matches the inherited slot we'll fall back to after removal.
	TArray<FGuid> GuidsToRemove;
	for (const TSharedPtr<FProxyTableRow>& SelectedRow : Selected)
	{
		if (!SelectedRow.IsValid() || SelectedRow->Kind != ERowKind::InheritedOverridden)
		{
			continue;
		}
		UProxyTable* SelectedTable = SelectedRow->ProxyTable.Get();
		if (!SelectedTable || !SelectedTable->Entries.IsValidIndex(SelectedRow->RowIndex))
		{
			continue;
		}
		GuidsToRemove.AddUnique(SelectedTable->Entries[SelectedRow->RowIndex].GetGuid());
	}

	if (GuidsToRemove.IsEmpty())
	{
		return;
	}

	{
		const FScopedTransaction Transaction(LOCTEXT("Remove Proxy Row Overrides", "Remove Proxy Row Overrides"));
		EditingTable->Modify(true);
		EditingTable->Entries.RemoveAll([&GuidsToRemove](const FProxyEntry& Entry)
		{
			return GuidsToRemove.Contains(Entry.GetGuid());
		});
		EditingTable->PostEditChange();
	}

	UpdateTableRows();
	// After removal these GUIDs render as InheritedReadOnly rows in the same slots — reselect them.
	SelectByGuids(GuidsToRemove);
}

bool FProxyTableEditor::CanOverrideSelection() const
{
	if (!TableView.IsValid())
	{
		return false;
	}
	TArray<TSharedPtr<FProxyTableRow>> Selected;
	TableView->GetSelectedItems(Selected);
	for (const TSharedPtr<FProxyTableRow>& SelectedRow : Selected)
	{
		if (SelectedRow.IsValid() && SelectedRow->Kind == ERowKind::InheritedReadOnly)
		{
			return true;
		}
	}
	return false;
}

bool FProxyTableEditor::CanRemoveOverrideSelection() const
{
	if (!TableView.IsValid())
	{
		return false;
	}
	TArray<TSharedPtr<FProxyTableRow>> Selected;
	TableView->GetSelectedItems(Selected);
	for (const TSharedPtr<FProxyTableRow>& SelectedRow : Selected)
	{
		if (SelectedRow.IsValid() && SelectedRow->Kind == ERowKind::InheritedOverridden)
		{
			return true;
		}
	}
	return false;
}

void FProxyTableEditor::DeleteSelectedRows()
{
	const FScopedTransaction Transaction(LOCTEXT("Delete Row Transaction", "Delete Row"));
	DeleteSelectedRowsInternal();
}

void FProxyTableEditor::DeleteSelectedRowsInternal()
{
	UProxyTable* ProxyTable = Cast<UProxyTable>(EditingObjects[0]);

	// GetSelectedRowIndicesInCurrentTable already filters inherited rows (read-only here)
	// and returns indices sorted ascending — iterate in reverse so earlier indices stay valid.
	const TArray<int32> RowsToDelete = GetSelectedRowIndicesInCurrentTable();
	if (RowsToDelete.IsEmpty())
	{
		return;
	}

	ProxyTable->Modify(true);

	for (int32 i = RowsToDelete.Num() - 1; i >= 0; --i)
	{
		ProxyTable->Entries.RemoveAt(RowsToDelete[i]);
	}

	ProxyTable->PostEditChange();

	ClearSelectedRows();
	UpdateTableRows();
}
	
	
void FProxyTableEditor::ClearSelectedRows() 
{
	for(UObject* SelectedRow : SelectedRows)
	{
		SelectedRow->RemoveFromRoot();
	}
	SelectedRows.SetNum(0);
	if (TableView.IsValid())
	{
		TableView->ClearSelection();
	}
	SelectRootProperties();
}
	
void FProxyTableEditor::SelectRow(TSharedPtr<FProxyTableRow> Row)
{
	if (!TableView.IsValid())
	{
		return;
	}

	if (!TableView->IsItemSelected(Row))
	{
		TableView->ClearSelection();
		TableView->SetItemSelection(Row, true, ESelectInfo::OnMouseClick);
	}
}

bool FProxyTableEditor::IsRowSelected(TSharedPtr<FProxyTableRow> Row) const
{
	return TableView.IsValid() && Row.IsValid() && TableView->IsItemSelected(Row);
}

void FProxyTableEditor::RefreshRowSelectionDetails()
{
	// Flat bag schema mirroring SChooserTableViewModel::RefreshRowSelectionDetails — one
	// top-level property per FProxyEntry field. Each property has the same name on every
	// UProxyRowDetails, which is what gives the details view native multi-edit support.
	FPropertyBagPropertyDesc ProxyDescription(FName("Proxy"), EPropertyBagPropertyType::Object, UProxyAsset::StaticClass());

	FPropertyBagPropertyDesc KeyDescription(FName("Key"), EPropertyBagPropertyType::Name);

	// Mirrors FProxyEntry::ValueStruct's UPROPERTY meta so the FInstancedStruct picker
	// only offers FObjectChooserBase descendants.
	FPropertyBagPropertyDesc ValueDescription(FName("Value"), EPropertyBagPropertyType::Struct, FInstancedStruct::StaticStruct());
	ValueDescription.MetaData.Emplace(FPropertyBagPropertyDescMetaData(FName("ExcludeBaseStruct"), FString()));
	ValueDescription.MetaData.Emplace(FPropertyBagPropertyDescMetaData(FName("BaseStruct"), TEXT("/Script/Chooser.ObjectChooserBase")));

	FPropertyBagPropertyDesc OutputDescription(FName("OutputStructData"),
		EPropertyBagContainerType::Array, EPropertyBagPropertyType::Struct, FProxyStructOutput::StaticStruct());

	FPropertyBagPropertyDesc CommentDescription(FName("Comment"), EPropertyBagPropertyType::String);

	const TArray<FPropertyBagPropertyDesc> Descriptors = {ProxyDescription, KeyDescription, ValueDescription, OutputDescription, CommentDescription};

	TArray<UObject*> DetailsObjects;
	DetailsObjects.Reserve(SelectedRows.Num());

	for (TObjectPtr<UProxyRowDetails>& Selection : SelectedRows)
	{
		if (!Selection)
		{
			continue;
		}

		UProxyTable* SourceTable = Selection->ProxyTable;
		Selection->Properties.Reset();
		if (SourceTable && SourceTable->Entries.IsValidIndex(Selection->Row))
		{
			Selection->Properties.AddProperties(Descriptors);
			FProxyEntry& Entry = SourceTable->Entries[Selection->Row];

			Selection->Properties.SetValueObject(FName("Proxy"), Entry.Proxy);
			Selection->Properties.SetValueName(FName("Key"), Entry.Key);
			Selection->Properties.SetValueStruct(
				FName("Value"),
				FConstStructView(FInstancedStruct::StaticStruct(), reinterpret_cast<const uint8*>(&Entry.ValueStruct)));

			// Populate the OutputStructData array element-by-element.
			TValueOrError<FPropertyBagArrayRef, EPropertyBagResult> ArrayResult =
				Selection->Properties.GetMutableArrayRef(FName("OutputStructData"));
			if (ArrayResult.IsValid())
			{
				FPropertyBagArrayRef ArrayRef = ArrayResult.GetValue();
				for (const FProxyStructOutput& Output : Entry.OutputStructData)
				{
					const int32 NewIndex = ArrayRef.AddValue();
					ArrayRef.SetValueStruct(NewIndex,
						FConstStructView(FProxyStructOutput::StaticStruct(), reinterpret_cast<const uint8*>(&Output)));
				}
			}

			Selection->Properties.SetValueString(FName("Comment"), Entry.Comment);
		}

		DetailsObjects.Add(Selection.Get());
	}

	if (DetailsView.IsValid())
	{
		if (DetailsObjects.IsEmpty())
		{
			DetailsView->SetObjects(EditingObjects);
		}
		else
		{
			DetailsView->SetObjects(DetailsObjects);
		}
	}
}

void FProxyTableEditor::SelectInsertedRange(int32 StartIndex, int32 Count)
{
	// StartIndex/Count refer to Entries indices (not TableRows indices), so delegate
	// to SelectByOwnRowIndices which walks the tree to find the matching visual rows.
	TArray<int32, TInlineAllocator<8>> OwnIndices;
	OwnIndices.Reserve(Count);
	for (int32 i = 0; i < Count; ++i)
	{
		OwnIndices.Add(StartIndex + i);
	}
	SelectByOwnRowIndices(OwnIndices);
}

void FProxyTableEditor::SelectByOwnRowIndices(TConstArrayView<int32> InOwnIndices)
{
	ClearSelectedRows();
	if (!TableView.IsValid() || InOwnIndices.IsEmpty() || EditingObjects.IsEmpty())
	{
		return;
	}
	UProxyTable* EditingTable = Cast<UProxyTable>(EditingObjects[0]);
	if (!EditingTable)
	{
		return;
	}

	TSet<int32> Wanted;
	Wanted.Reserve(InOwnIndices.Num());
	for (int32 OwnIndex : InOwnIndices)
	{
		Wanted.Add(OwnIndex);
	}

	auto TryMatchRow = [&](const TSharedPtr<FProxyTableRow>& InRow)
	{
		if (!InRow.IsValid() || InRow->RowIndex < 0) return;
		if (InRow->ProxyTable != EditingTable) return;
		if (Wanted.Contains(InRow->RowIndex))
		{
			TableView->SetItemSelection(InRow, true, ESelectInfo::Direct);
		}
	};

	for (const TSharedPtr<FProxyTableRow>& Row : TableRows)
	{
		TryMatchRow(Row);
		for (const TSharedPtr<FProxyTableRow>& Child : Row->Children)
		{
			TryMatchRow(Child);
		}
	}
}

void FProxyTableEditor::SelectByGuids(TConstArrayView<FGuid> InGuids)
{
	ClearSelectedRows();
	if (!TableView.IsValid() || InGuids.IsEmpty())
	{
		return;
	}

	TSet<FGuid> WantedGuids;
	WantedGuids.Reserve(InGuids.Num());
	for (const FGuid& Guid : InGuids)
	{
		WantedGuids.Add(Guid);
	}

	// Walk both top-level rows (Local Additions, AddRow button, inherited headers) and the headers'
	// children. Match by the underlying FProxyEntry's GUID rather than (Table, RowIndex) so that
	// InheritedOverridden rows — which point at OwnTable — also match correctly when the user
	// asked to reselect by the inherited slot's GUID.
	auto TryMatchRow = [&](const TSharedPtr<FProxyTableRow>& InRow)
	{
		if (!InRow.IsValid() || InRow->RowIndex < 0 || !InRow->ProxyTable.IsValid())
		{
			return;
		}
		UProxyTable* InRowTable = InRow->ProxyTable.Get();
		if (!InRowTable->Entries.IsValidIndex(InRow->RowIndex))
		{
			return;
		}
		const FGuid RowGuid = InRowTable->Entries[InRow->RowIndex].GetGuid();
		if (WantedGuids.Contains(RowGuid))
		{
			TableView->SetItemSelection(InRow, true, ESelectInfo::Direct);
		}
	};

	for (const TSharedPtr<FProxyTableRow>& Row : TableRows)
	{
		TryMatchRow(Row);
		for (const TSharedPtr<FProxyTableRow>& Child : Row->Children)
		{
			TryMatchRow(Child);
		}
	}
}

void FProxyTableEditor::TreeViewExpansionChanged(TSharedPtr<FProxyTableEditor::FProxyTableRow> InItem, bool bShouldBeExpanded)
{
	if (InItem->RowIndex == SProxyTableRow::SpecialIndex_InheritedFrom)
	{
		ImportedTablesExpansionState.Add(InItem->ProxyTable.Get(), bShouldBeExpanded);
	}
}


void FProxyTableEditor::UpdateTableColumns()
{
	HeaderRow->ClearColumns();
	HeaderRow->AddColumn(SHeaderRow::Column("Handles")
					.DefaultLabel(FText())
					.ManualWidth(30));

	HeaderRow->AddColumn(SHeaderRow::Column("Key")
					.DefaultLabel(LOCTEXT("KeyColumnName", "Proxy"))
					.ManualWidth(500));



	HeaderRow->AddColumn(SHeaderRow::Column("Value")
					.DefaultLabel(LOCTEXT("ValueColumnName", "Value"))
					.ManualWidth(500));

	HeaderRow->AddColumn(SHeaderRow::Column("Comment")
					.DefaultLabel(LOCTEXT("CommentColumnName", "Comment"))
					.ManualWidth(300));

	HeaderRow->AddColumn(SHeaderRow::Column("Override")
					.DefaultLabel(FText())
					.ManualWidth(32));
}

TSharedRef<SDockTab> FProxyTableEditor::SpawnTableTab( const FSpawnTabArgs& Args )
{
	check( Args.GetTabId() == TableTabId );

	UProxyTable* ProxyTable = Cast<UProxyTable>(EditingObjects[0]);
	
	CreateRowComboButton = SNew(SComboButton)
		.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
		.ButtonContent()
		[
			SNew(STextBlock).Text(LOCTEXT("AddRow", "+ Add Row"))
		]
		.OnGetMenuContent_Lambda([this]()
		{
			FStructViewerInitializationOptions Options;
			Options.StructFilter = MakeShared<ChooserEditor::FStructFilter>(FObjectChooserBase::StaticStruct());
			Options.NameTypeToDisplay = EStructViewerNameTypeToDisplay::DisplayName;
			
			TSharedRef<SWidget> Widget = FModuleManager::LoadModuleChecked<FStructViewerModule>("StructViewer").CreateStructViewer(Options, FOnStructPicked::CreateLambda([this](const UScriptStruct* ChosenStruct)
			{
				CreateRowComboButton->SetIsOpen(false);
				UProxyTable* ProxyTable = Cast<UProxyTable>(EditingObjects[0]);
				const FScopedTransaction Transaction(LOCTEXT("Add Row Transaction", "Add Row"));
				ProxyTable->Modify(true);

				ProxyTable->Entries.SetNum(ProxyTable->Entries.Num() + 1);
				ProxyTable->Entries.Last().ValueStruct.InitializeAs(ChosenStruct);
				ProxyTable->PostEditChange();
				UpdateTableRows();
			}));
			
			return Widget;
		});

	HeaderRow = SNew(SHeaderRow);
	
	TableView = SNew(STreeView<TSharedPtr<FProxyTableRow>>)
    			.TreeItemsSource(&TableRows)
			.OnExpansionChanged(this, &FProxyTableEditor::TreeViewExpansionChanged)
				.OnGetChildren_Lambda( [] (TSharedPtr<FProxyTableRow> Row, TArray<TSharedPtr<FProxyTableRow>>& OutChildren)
				{
					OutChildren = Row->Children;
				})
				.OnKeyDownHandler_Lambda([this](const FGeometry&, const FKeyEvent& Event)
				{
					if (ToolkitCommands->ProcessCommandBindings(Event))
					{
						return FReply::Handled();
					}
					return FReply::Unhandled();
				})
				.OnContextMenuOpening_Lambda([this]() -> TSharedPtr<SWidget>
				{
					const bool bShouldCloseWindowAfterMenuSelection = true;
					FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, ToolkitCommands);
					MenuBuilder.BeginSection("ProxyTableRowActions", LOCTEXT("ProxyTableRowActions", "Proxy Table"));
					{
						MenuBuilder.AddMenuEntry(FGenericCommands::Get().Cut);
						MenuBuilder.AddMenuEntry(FGenericCommands::Get().Copy);
						MenuBuilder.AddMenuEntry(FGenericCommands::Get().Paste);
						MenuBuilder.AddMenuEntry(FGenericCommands::Get().Duplicate);
						MenuBuilder.AddMenuEntry(FGenericCommands::Get().Delete);
					}
					MenuBuilder.EndSection();
					MenuBuilder.BeginSection("ProxyTableInheritance", LOCTEXT("ProxyTableInheritance", "Inheritance"));
					{
						MenuBuilder.AddMenuEntry(FProxyTableEditorCommands::Get().OverrideRow);
						MenuBuilder.AddMenuEntry(FProxyTableEditorCommands::Get().RemoveOverride);
					}
					MenuBuilder.EndSection();
					return MenuBuilder.MakeWidget();
				})
				.OnSelectionChanged_Lambda([this](TSharedPtr<FProxyTableRow>, ESelectInfo::Type)
				{
					// Rebuild SelectedRows from the tree's full current selection so Shift/Ctrl+Click
					// produce a multi-row selection instead of collapsing to the last clicked row.
					for (UObject* SelectedRow : SelectedRows)
					{
						SelectedRow->RemoveFromRoot();
					}
					SelectedRows.SetNum(0);

					if (TableView.IsValid())
					{
						TArray<TSharedPtr<FProxyTableRow>> CurrentSelection;
						TableView->GetSelectedItems(CurrentSelection);

						for (const TSharedPtr<FProxyTableRow>& Item : CurrentSelection)
						{
							if (!Item.IsValid())
							{
								continue;
							}
							TObjectPtr<UProxyRowDetails> Selection = NewObject<UProxyRowDetails>();
							Selection->ProxyTable = Item->ProxyTable.Get();
							Selection->Row = Item->RowIndex;
							Selection->AddToRoot();
							SelectedRows.Add(Selection);
						}
					}

					RefreshRowSelectionDetails();
				})
    			.OnGenerateRow_Raw(this, &FProxyTableEditor::GenerateTableRow)
				.HeaderRow(HeaderRow);
				

	UpdateTableColumns();
	UpdateTableRows();
	
	return SNew(SDockTab)
		.Label( LOCTEXT("ProxtTableTitle", "Proxy Table") )
		.TabColorScale( GetTabColorScale() )
		.OnCanCloseTab_Lambda([]() { return false; })
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchHint", "Search..."))
				.OnTextChanged_Lambda([this](const FText& InText)
				{
					SearchText = InText.ToString();
					UpdateTableRows(/*bForceRebuild=*/true);
				})
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SScrollBox).Orientation(Orient_Horizontal)
				+ SScrollBox::Slot()
				[
					TableView.ToSharedRef()
				]
			]
		];
}

namespace UE::Private
{
	// Walks the inheritance closure of a table and collects every entry GUID that
	// would be visible by inheritance. Cycle-safe via VisitedTables guard.
	void CollectInheritedGuids(const UProxyTable* Table, TSet<const UProxyTable*>& VisitedTables, TSet<FGuid>& OutGuids)
	{
		if (Table == nullptr || VisitedTables.Contains(Table))
		{
			return;
		}
		VisitedTables.Add(Table);

		for (const FProxyEntry& Entry : Table->Entries)
		{
			OutGuids.Add(Entry.GetGuid());
		}
		for (UProxyTable* Inherited : Table->InheritEntriesFrom)
		{
			CollectInheritedGuids(Inherited, VisitedTables, OutGuids);
		}
	}
}

void FProxyTableEditor::AddInheritedRows(UProxyTable* InheritedTable, UProxyTable* EditingTable, const TMap<FGuid, int32>& OwnEntryByGuid, TFunctionRef<bool(const FProxyEntry&)> InPassesFilter)
{
	if (InheritedTable == nullptr || ReferencedProxyTables.Find(InheritedTable))
	{
		return;
	}

	// Prevent infinite inheritance loops.
	ReferencedProxyTables.Add(InheritedTable);

	// "Inherited from <TableName>" header.
	TSharedPtr<FProxyTableRow> ParentTableRow =
		MakeShared<FProxyTableRow>(SProxyTableRow::SpecialIndex_InheritedFrom, InheritedTable, ERowKind::InheritedHeader);

	for (int32 i = 0; i < InheritedTable->Entries.Num(); ++i)
	{
		const FProxyEntry& InheritedEntry = InheritedTable->Entries[i];

		// Dedupe across multiple inherited tables (diamond inheritance) — first occurrence wins,
		// matching runtime resolution at UProxyTable::FindProxyObject.
		if (ReferencedProxyEntries.Find(InheritedEntry))
		{
			continue;
		}
		ReferencedProxyEntries.Add(InheritedEntry);

		// For overridden entries, test the override (own) entry; for read-only, test the inherited entry.
		if (const int32* OwnOverrideIndex = OwnEntryByGuid.Find(InheritedEntry.GetGuid()))
		{
			if (!InPassesFilter(EditingTable->Entries[*OwnOverrideIndex]))
			{
				continue;
			}
			// Override-in-place: row displays Own[*OwnOverrideIndex] (editable) but sits in the inherited slot.
			TSharedPtr<FProxyTableRow> OverrideRow =
				MakeShared<FProxyTableRow>(*OwnOverrideIndex, EditingTable, ERowKind::InheritedOverridden);
			OverrideRow->InheritedSourceTable = InheritedTable;
			OverrideRow->InheritedSourceIndex = i;
			ParentTableRow->Children.Add(OverrideRow);
		}
		else
		{
			if (!InPassesFilter(InheritedEntry))
			{
				continue;
			}
			ParentTableRow->Children.Add(
				MakeShared<FProxyTableRow>(i, InheritedTable, ERowKind::InheritedReadOnly));
		}
	}

	// Only add the header row if it has visible children.
	if (ParentTableRow->Children.Num() > 0)
	{
		TableRows.Add(ParentTableRow);

		bool* CachedExpansionState = ImportedTablesExpansionState.Find(InheritedTable);
		bool Expansion = CachedExpansionState ? *CachedExpansionState : true;
		TableView->SetItemExpansion(ParentTableRow, Expansion);
	}

	// Recursively descend into deeper inheritance.
	for (UProxyTable* DeeperInherited : InheritedTable->InheritEntriesFrom)
	{
		AddInheritedRows(DeeperInherited, EditingTable, OwnEntryByGuid, InPassesFilter);
	}
}

void FProxyTableEditor::UpdateTableRows(bool bForceRebuild)
{
	UProxyTable* ProxyTable = Cast<UProxyTable>(EditingObjects[0]);

	// Snapshot current row pointers so we can detect a no-op rebuild. The TableView's selection
	// set holds the previous TSharedPtrs by identity — replacing them invalidates that set and
	// wipes the user's selection (along with the in-flight UProxyRowDetails the Details panel
	// is editing) on every property-change refresh. We restore the previous pointers below if
	// the structural shape is unchanged.
	TArray<TSharedPtr<FProxyTableRow>> PrevRows = TableRows;

	TableRows.SetNum(0);
	ReferencedProxyEntries.Empty(ReferencedProxyEntries.Num());
	ReferencedProxyTables.Empty(ReferencedProxyTables.Num());

	// Build search tokens from the search text (space-separated, all must match).
	TArray<FString> SearchTokens;
	if (!SearchText.IsEmpty())
	{
		SearchText.ParseIntoArray(SearchTokens, TEXT(" "), /*bCullEmpty=*/true);
	}

	// Returns true if the given entry matches all search tokens (case-insensitive).
	// Each token must appear somewhere in the concatenated Proxy name + Key + Value text.
	auto PassesFilter = [&SearchTokens](const FProxyEntry& Entry) -> bool
	{
		if (SearchTokens.IsEmpty())
		{
			return true;
		}

		// Build searchable text from Proxy name, legacy Key, and Value.
		FString Searchable = GetNameSafe(Entry.Proxy);
		Searchable += TEXT(" ");
		Searchable += Entry.Key.ToString();
		Searchable += TEXT(" ");

		if (const FObjectChooserBase* Chooser = Entry.ValueStruct.GetPtr<FObjectChooserBase>())
		{
			FString DebugName;
			Chooser->GetDebugName(DebugName);
			if (DebugName.IsEmpty())
			{
#if WITH_EDITOR
				Searchable += GetNameSafe(Chooser->GetReferencedObject());
#endif
			}
			else
			{
				Searchable += DebugName;
			}
		}

		for (const FString& Token : SearchTokens)
		{
			if (Searchable.Find(Token, ESearchCase::IgnoreCase) == INDEX_NONE)
			{
				return false;
			}
		}
		return true;
	};

	// Pre-pass A: map every Own entry's GUID to its index so AddInheritedRows can detect overrides
	// without an O(N*M) lookup. First occurrence wins to match runtime resolution.
	// Note: duplicate GUIDs within a single table can occur after Duplicate/Paste (the GUID is
	// the UProxyAsset's identity, not the FProxyEntry's). FindOrAdd silently keeps the first,
	// which matches runtime FindProxyObject semantics.
	TMap<FGuid, int32> OwnEntryByGuid;
	OwnEntryByGuid.Reserve(ProxyTable->Entries.Num());
	for (int32 i = 0; i < ProxyTable->Entries.Num(); ++i)
	{
		OwnEntryByGuid.FindOrAdd(ProxyTable->Entries[i].GetGuid(), i);
	}

	// Pre-pass B: walk the inheritance closure to learn which GUIDs come from inheritance.
	// Own entries whose GUID appears here are overrides; entries whose GUID does NOT appear
	// are Local Additions (displayed in their own top section).
	TSet<FGuid> InheritedGuids;
	{
		TSet<const UProxyTable*> Visited;
		for (const UProxyTable* Inherited : ProxyTable->InheritEntriesFrom)
		{
			UE::Private::CollectInheritedGuids(Inherited, Visited, InheritedGuids);
		}
	}

	// Emit Local Additions: Own entries whose GUID is NOT in the inheritance closure.
	for (int32 i = 0; i < ProxyTable->Entries.Num(); ++i)
	{
		if (!InheritedGuids.Contains(ProxyTable->Entries[i].GetGuid()) && PassesFilter(ProxyTable->Entries[i]))
		{
			TableRows.Add(MakeShared<FProxyTableRow>(i, ProxyTable, ERowKind::LocalAddition));
			ReferencedProxyEntries.Add(ProxyTable->Entries[i]);
		}
	}

	// Trailing "+ Add Row" pseudo-row.
	TableRows.Add(MakeShared<FProxyTableRow>(SProxyTableRow::SpecialIndex_AddRow, ProxyTable, ERowKind::AddRowButton));

	// Emit inherited sections, substituting overrides in place.
	for (UProxyTable* InheritedTable : ProxyTable->InheritEntriesFrom)
	{
		AddInheritedRows(InheritedTable, ProxyTable, OwnEntryByGuid, PassesFilter);
	}

	// Cell widgets read every displayed value via _Lambda getters from the underlying entries,
	// so a refresh that leaves (RowIndex, ProxyTable, Kind) — including children — unchanged
	// needs no list rebuild, just a repaint. In that case we revert to the previous shared
	// pointers so the TableView's selection set stays valid and the Details panel doesn't get
	// torn down mid-edit.
	auto SameShape = [](const TSharedPtr<FProxyTableRow>& A, const TSharedPtr<FProxyTableRow>& B)
	{
		if (!A.IsValid() || !B.IsValid())
		{
			return A.IsValid() == B.IsValid();
		}
		if (A->RowIndex != B->RowIndex || A->ProxyTable != B->ProxyTable || A->Kind != B->Kind)
		{
			return false;
		}
		// Also compare override source so a change in the inherited backing slot
		// (e.g. via multi-table undo) invalidates the cached row correctly.
		if (A->Kind == ERowKind::InheritedOverridden)
		{
			if (A->InheritedSourceTable != B->InheritedSourceTable || A->InheritedSourceIndex != B->InheritedSourceIndex)
			{
				return false;
			}
		}
		return true;
	};

	bool bShapeMatches = (TableRows.Num() == PrevRows.Num());
	for (int32 i = 0; bShapeMatches && i < TableRows.Num(); ++i)
	{
		const TSharedPtr<FProxyTableRow>& NewRow = TableRows[i];
		const TSharedPtr<FProxyTableRow>& OldRow = PrevRows[i];
		if (!SameShape(NewRow, OldRow))
		{
			bShapeMatches = false;
			break;
		}
		if (!NewRow.IsValid() || !OldRow.IsValid())
		{
			continue;
		}
		if (NewRow->Children.Num() != OldRow->Children.Num())
		{
			bShapeMatches = false;
			break;
		}
		for (int32 c = 0; c < NewRow->Children.Num(); ++c)
		{
			if (!SameShape(NewRow->Children[c], OldRow->Children[c]))
			{
				bShapeMatches = false;
				break;
			}
		}
	}

	if (bShapeMatches && !bForceRebuild)
	{
		TableRows = MoveTemp(PrevRows);
		if (TableView.IsValid())
		{
			TableView->RequestListRefresh();
		}
	}
	else if (TableView.IsValid())
	{
		// Snapshot selected row GUIDs before the rebuild wipes the shared pointers,
		// so we can restore the selection afterward.
		TArray<FGuid> PreviousSelectionGuids;
		for (const TObjectPtr<UProxyRowDetails>& Row : SelectedRows)
		{
			if (Row && Row->ProxyTable && Row->ProxyTable->Entries.IsValidIndex(Row->Row))
			{
				const FGuid Guid = Row->ProxyTable->Entries[Row->Row].GetGuid();
				if (Guid.IsValid())
				{
					PreviousSelectionGuids.AddUnique(Guid);
				}
			}
		}

		TableView->RebuildList();

		if (PreviousSelectionGuids.Num() > 0)
		{
			SelectByGuids(PreviousSelectionGuids);
		}
	}
}

void FProxyTableEditor::OnObjectTransacted(UObject* InObject, const FTransactionObjectEvent& InTransactionObjectEvent)
{
	if (UProxyTable* ModifiedProxyTable = Cast<UProxyTable>(InObject))
	{
		if (ReferencedProxyTables.Contains(ModifiedProxyTable))
		{
			// Force rebuild: undo/redo of a row move restores the old Entries array which
			// shuffles data while keeping the same row count and sequential indices, making
			// the SameShape optimisation incorrectly reuse stale cell widgets.
			UpdateTableRows(/*bForceRebuild=*/true);

			// If the modified table is the one being edited, refresh the property bags
			// so external edits (or undo/redo of bag writes) propagate back into the details panel.
			if (!EditingObjects.IsEmpty() && ModifiedProxyTable == EditingObjects[0])
			{
				RefreshRowSelectionDetails();
			}
		}
		return;
	}

	// User edited the property bag in the details panel — copy each top-level bag value
	// back onto the underlying FProxyEntry. Undo/redo of that bag write retransacts the
	// same UProxyRowDetails, so this path also covers the inverse direction.
	if (UProxyRowDetails* RowDetails = Cast<UProxyRowDetails>(InObject))
	{
		UProxyTable* EditingTable = EditingObjects.IsEmpty() ? nullptr : Cast<UProxyTable>(EditingObjects[0]);
		if (!EditingTable || RowDetails->ProxyTable != EditingTable)
		{
			return;
		}
		if (!EditingTable->Entries.IsValidIndex(RowDetails->Row))
		{
			return;
		}

		FProxyEntry& Entry = EditingTable->Entries[RowDetails->Row];

		if (TValueOrError<UObject*, EPropertyBagResult> ProxyResult =
				RowDetails->Properties.GetValueObject(FName("Proxy"), UProxyAsset::StaticClass());
			ProxyResult.IsValid())
		{
			Entry.Proxy = Cast<UProxyAsset>(ProxyResult.GetValue());
		}
		else
		{
			UE_LOGF(LogTemp, Warning, "ProxyTableEditor: Failed to read 'Proxy' from property bag for row %d.", RowDetails->Row);
		}

		if (TValueOrError<FName, EPropertyBagResult> KeyResult =
				RowDetails->Properties.GetValueName(FName("Key"));
			KeyResult.IsValid())
		{
			Entry.Key = KeyResult.GetValue();
		}
		else
		{
			UE_LOGF(LogTemp, Warning, "ProxyTableEditor: Failed to read 'Key' from property bag for row %d.", RowDetails->Row);
		}

		if (TValueOrError<FStructView, EPropertyBagResult> ValueResult =
				RowDetails->Properties.GetValueStruct(FName("Value"), FInstancedStruct::StaticStruct());
			ValueResult.IsValid())
		{
			Entry.ValueStruct = ValueResult.GetValue().Get<FInstancedStruct>();
		}
		else
		{
			UE_LOGF(LogTemp, Warning, "ProxyTableEditor: Failed to read 'Value' from property bag for row %d.", RowDetails->Row);
		}

		if (TValueOrError<const FPropertyBagArrayRef, EPropertyBagResult> ArrayResult =
				RowDetails->Properties.GetArrayRef(FName("OutputStructData"));
			ArrayResult.IsValid())
		{
			const FPropertyBagArrayRef& ArrayRef = ArrayResult.GetValue();
			Entry.OutputStructData.Reset();
			Entry.OutputStructData.Reserve(ArrayRef.Num());
			for (int32 i = 0; i < ArrayRef.Num(); ++i)
			{
				if (TValueOrError<FStructView, EPropertyBagResult> ElemResult =
						ArrayRef.GetValueStruct(i, FProxyStructOutput::StaticStruct());
					ElemResult.IsValid())
				{
					Entry.OutputStructData.Add(ElemResult.GetValue().Get<FProxyStructOutput>());
				}
			}
		}

		if (TValueOrError<FString, EPropertyBagResult> CommentResult =
				RowDetails->Properties.GetValueString(FName("Comment"));
			CommentResult.IsValid())
		{
			Entry.Comment = CommentResult.GetValue();
		}

		EditingTable->MarkPackageDirty();
		UpdateTableRows();
	}
}

void FProxyTableEditor::OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap)
{
	bool bChangedAny = false;

	// Refresh our details view if one of the objects replaced was in the map. This gets called before the reinstance GC fixup, so we might as well fixup EditingObjects now too
	for (int32 i = 0; i < EditingObjects.Num(); i++)
	{
		UObject* SourceObject = EditingObjects[i];
		UObject* ReplacedObject = ReplacementMap.FindRef(SourceObject);

		if (ReplacedObject && ReplacedObject != SourceObject)
		{
			EditingObjects[i] = ReplacedObject;
			bChangedAny = true;
		}
	}

	if (bChangedAny)
	{
		DetailsView->SetObjects(EditingObjects);
	}
}

FString FProxyTableEditor::GetWorldCentricTabPrefix() const
{
	return LOCTEXT("WorldCentricTabPrefix", "Generic Asset ").ToString();
}
	
TSharedRef<FProxyTableEditor> FProxyTableEditor::CreateEditor( const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, UObject* ObjectToEdit, FGetDetailsViewObjects GetDetailsViewObjects )
{
	TSharedRef< FProxyTableEditor > NewEditor( new FProxyTableEditor() );

	TArray<UObject*> ObjectsToEdit;
	ObjectsToEdit.Add( ObjectToEdit );
	NewEditor->InitEditor( Mode, InitToolkitHost, ObjectsToEdit, GetDetailsViewObjects );

	return NewEditor;
}

TSharedRef<FProxyTableEditor> FProxyTableEditor::CreateEditor( const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, const TArray<UObject*>& ObjectsToEdit, FGetDetailsViewObjects GetDetailsViewObjects )
{
	TSharedRef< FProxyTableEditor > NewEditor( new FProxyTableEditor() );
	NewEditor->InitEditor( Mode, InitToolkitHost, ObjectsToEdit, GetDetailsViewObjects );
	return NewEditor;
}

/// Result widgets
///
	
TSharedRef<SWidget> CreateProxyTablePropertyWidget(bool bReadOnly, UObject* TransactionObject, void* Value, UClass* ResultBaseClass, ::UE::ChooserEditor::FChooserWidgetValueChanged ValueChanged)
{
	IHasContextClass* HasContextClass = Cast<IHasContextClass>(TransactionObject);

	FProxyTableContextProperty* ContextProperty = reinterpret_cast<FProxyTableContextProperty*>(Value);

	return SNew(::UE::ChooserEditor::SPropertyAccessChainWidget).ContextClassOwner(HasContextClass).AllowFunctions(false).BindingColor("ClassPinTypeColor").TypeFilter("UProxyTable*")
	.PropertyBindingValue(&ContextProperty->Binding)
	.OnValueChanged(ValueChanged);
}

TSharedRef<SWidget> CreateLookupProxyWidget(bool bReadOnly, UObject* TransactionObject, void* Value, UClass* ResultBaseClass, ::UE::ChooserEditor::FChooserWidgetValueChanged ValueChanged)
{
	FLookupProxy* LookupProxy = static_cast<FLookupProxy*>(Value);

	TSharedPtr<SWidget> ProxyTableWidget = ::UE::ChooserEditor::FObjectChooserWidgetFactories::CreateWidget(false, TransactionObject, LookupProxy->ProxyTable.GetMutableMemory(),LookupProxy->ProxyTable.GetScriptStruct(), ResultBaseClass);

	
	TSharedRef<SWidget> ProxyAssetWidget =SNew(SObjectPropertyEntryBox)
    		.IsEnabled(!bReadOnly)
    		.AllowedClass(UProxyAsset::StaticClass())
			.DisplayBrowse(false)
			.DisplayUseSelected(false)
    		.ObjectPath_Lambda([LookupProxy](){ return LookupProxy->Proxy.GetPath();})
    		.OnShouldFilterAsset_Lambda([ResultBaseClass](const FAssetData& AssetData)
    		{
    			if (ResultBaseClass == nullptr)
    			{
    				return false;
    			}
    			if (AssetData.IsInstanceOf(UProxyAsset::StaticClass()))
    			{
    				if (UProxyAsset* Proxy = Cast<UProxyAsset>(AssetData.GetAsset()))
    				{
    					return !(Proxy->Type && Proxy->Type->IsChildOf(ResultBaseClass));
    				}
    			}
    			return true;
    		})
    		.OnObjectChanged_Lambda([TransactionObject, LookupProxy, ValueChanged](const FAssetData& AssetData)
    		{
    			const FScopedTransaction Transaction(LOCTEXT("Edit Chooser", "Edit Chooser"));
    			TransactionObject->Modify(true);
    			LookupProxy->Proxy = Cast<UProxyAsset>(AssetData.GetAsset());
    			TransactionObject->PostEditChange();
    			ValueChanged.ExecuteIfBound();
    		});

	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		[
			ProxyTableWidget ? ProxyTableWidget.ToSharedRef() : SNullWidget::NullWidget
		]
		+SHorizontalBox::Slot()
		[
			ProxyAssetWidget
		];
}

void FProxyTableEditor::RegisterWidgets()
{
	::UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterWidgetCreator(FLookupProxy::StaticStruct(), CreateLookupProxyWidget);
	::UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterWidgetCreator(FProxyTableContextProperty::StaticStruct(), CreateProxyTablePropertyWidget);
	
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomClassLayout("ProxyRowDetails", FOnGetDetailCustomizationInstance::CreateStatic(&FProxyRowDetails::MakeInstance));	
}
	
}

#undef LOCTEXT_NAMESPACE
