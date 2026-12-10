// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabToolkit.h"

#include "AccessSpecifier/VerseAccessPreview.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "Columns/EntityEditorWidgetColumns.h" // FHideEntityGuidsTag
#include "Columns/EntityIdentificationColumns.h" // FEntityTag
#include "Columns/SlateDelegateColumns.h"
#include "Columns/VerseAccessSpecifierColumns.h"
#include "Columns/WidgetDecoratorColumns.h" // FTedsTrackHoverTag
#include "Components/AssetComponentHelpers.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "EditorModeManager.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Engine/Blueprint.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "EntityPrefabEditorContextMenu.h"
#include "EntityPrefabEditorSettings.h"
#include "LevelEditor.h"
#include "MeshEntityComponent.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SceneGraphEditorSettings.h"
#include "SSubobjectEditor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TedsAlertColumns.h"
#include "TedsEditorCompatibility/Public/Factories/TedsEditorHierarchyFactory.h"
#include "TedsFilter.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowHandleSortNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "TedsTypeInfoUtils.h"
#include "ToolMenus.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "Widgets/Composite/STedsCompositeHierarchyViewer.h"
#include "Widgets/TableViewerWidgetDropHandler.h"

#define LOCTEXT_NAMESPACE "EntityPrefabToolkit"

namespace EntityPrefabToolkitLocals
{
	// Defined in EntityPrefabToolkitSelection.cpp.
	extern TAutoConsoleVariable<bool> CVarUseMultiSelectInEntityPrefabEditor;

	TAutoConsoleVariable<bool> CVarPersistTedsUIRowsInPrefabEditor(
		TEXT("EntityEditor.PersistTedsUIRowsInPrefabEditor"),
		true,
		TEXT("If true, the TEDS Hierarchy Viewer will not remove the Row Widget UI Rows when the Prefab Editor is closed and persist them throughout the editor session."));

	TAutoConsoleVariable<bool> CVarUseFavoritesWidgets(
		TEXT("UnifiedFavorites.PrefabEditorOutliner.Widget"),
		false,
		TEXT("Use unified favorites in the Prefab Editor Outliner"));

	bool PersistTedsUIRowsInPrefabEditor()
	{
		return CVarPersistTedsUIRowsInPrefabEditor->GetBool();
	}

	bool UseFavoriteWidgets()
	{
		return CVarUseFavoritesWidgets->GetBool();
	}

	// Filter function to check whether a row should be displayed in the hierarchy viewer. Visibility toggles are read
	// from UEntityPrefabEditorSettings on every call so updates to the settings take effect on the next refresh.
	bool ShouldDisplayRowInHierarchyViewer(UE::Editor::DataStorage::ICoreProvider* Storage,
		UE::Editor::DataStorage::RowHandle InRowHandle, 
		const UWorld* InPrefabEditorWorld,
		const UEntityPrefabEditorSettings* Settings)
	{
		using namespace UE::Editor::DataStorage::Queries;
		
		if (const FTypedElementWorldColumn* WorldColumn = Storage->GetColumn<FTypedElementWorldColumn>(InRowHandle))
		{
			if (WorldColumn->World.Get() != InPrefabEditorWorld)
			{
				return false;
			}
		}
		// No world column also means that this entity is not a part of this prefab
		else
		{
			return false;
		}

		// Ghost rows for removed entities/components are gated by their own toggles.
		if (Storage->HasColumns<FPrefabRemovedEntityTag>(InRowHandle))
		{
			return Settings && Settings->bShowRemovedEntitiesInOutliner;
		}
		if (Storage->HasColumns<FPrefabRemovedComponentColumn>(InRowHandle))
		{
			return Settings && Settings->bShowRemovedComponentsInOutliner;
		}

		if (Storage->HasColumns<FEntityComponentTag>(InRowHandle))
		{
			if (!Settings || !Settings->bShowComponentsInOutliner)
			{
				return false;
			}

			if (const FTypedElementUObjectColumn* const ComponentObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(InRowHandle))
			{
				if (const verse::component* const Component = Cast<verse::component>(ComponentObjectColumn->Object.Get()))
				{
					if (Component->Entity)
					{
						const RowHandle OwnerRow = Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Component->Entity));
						if (!Storage->IsRowAvailable(OwnerRow))
						{
							return false;
						}
					}
				}
			}
		}

		return true;
	}

	// Currently this information is contained in the Compiler Scope, once it is extracted out, replace this with that
	// functionality 'IsAuthoredByEpic'
	TArray<FString> EpicInternalPrefixes
	{
		"Verse.org",
		"UnrealEngine.com",
		"Fortnite.com"
	};

	// A custom query stack node to filter out entities that don't belong to the prefab editor's world (i.e should not be displayed in the hierarchy viewer)
	class FPrefabEditorWorldNode : public UE::Editor::DataStorage::QueryStack::IRowNode
	{
	public:
		
		FPrefabEditorWorldNode(UE::Editor::DataStorage::ICoreProvider* InStorage, TSharedRef<IRowNode> InParent, TWeakObjectPtr<UWorld> InWorld)
			: Storage(InStorage)
			, Parent(MoveTemp(InParent))
			, World(MoveTemp(InWorld))
		{
			UpdateRows();
		}
		
		virtual ~FPrefabEditorWorldNode() override = default;
		
		/** Retrieve access to the rows used by this node. */
		virtual UE::Editor::DataStorage::FRowHandleArrayView GetRows() const override
		{
			return Rows.GetRows();
		}
		
		virtual UE::Editor::DataStorage::FRowHandleArray& GetMutableRows() override
		{
			return Rows;
		}
		
		virtual RevisionId GetRevision() const override
		{
			return Revision;
		}
		
		virtual void VisitParents(ParentListCallback Callback) override
		{
			Callback(Parent);
		}

		void UpdateRows()
		{
			Rows.Empty();

			const UEntityPrefabEditorSettings* Settings = GetDefault<UEntityPrefabEditorSettings>();
			for (UE::Editor::DataStorage::RowHandle Row : Parent->GetRows())
			{
				if (ShouldDisplayRowInHierarchyViewer(Storage, Row, World.Get(), Settings))
				{
					Rows.Add(Row);
				}
			}
		}

		// Re-evaluate visibility from current UEntityPrefabEditorSettings and refresh the row set. Called by show-toggle
		// callbacks after the relevant settings field has been written and saved.
		void RefreshVisibility()
		{
			// Update() only refreshes on parent-revision change, so a settings-driven toggle won't otherwise refresh Rows
			UpdateRows();
			// Tell downstream consumers our output changed
			Revision++;
		}

	protected:
		virtual void Update(FTimespan AllottedTime) override
		{
			if (Parent->GetRevision() != CachedParentRevision)
			{
				UpdateRows();
				CachedParentRevision = Parent->GetRevision();
				Revision++;
			}
		}

		RevisionId Revision = 0;
		UE::Editor::DataStorage::ICoreProvider* Storage;
		TSharedRef<IRowNode> Parent;
		TWeakObjectPtr<UWorld> World;
		UE::Editor::DataStorage::FRowHandleArray Rows;
		RevisionId CachedParentRevision = TNumericLimits<RevisionId>::Max();
	};

// Drop handler for the TEDS hierarchy viewer that makes the prefab's editing verse scope live while a drop is evaluated/applied
class FEntityPrefabHierarchyDropHandler : public UE::Editor::FWidgetDropHandler
{
public:
	FEntityPrefabHierarchyDropHandler(TWeakPtr<UE::Editor::DataStorage::ITableViewer> InTableViewer,
		TWeakObjectPtr<UTypedElementSelectionSet> InSelectionSet, UE::Editor::DataStorage::RowHandle InScopeRow)
		: FWidgetDropHandler(InSelectionSet)
		, Inner(MakeUnique<UE::Editor::DataStorage::Widgets::FTableViewerWidgetDropHandler>(MoveTemp(InTableViewer), InSelectionSet))
		, ScopeRow(InScopeRow)
	{
	}

	virtual bool OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override
	{
		UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
		return Inner->OnDragEnter(Geometry, InputEvent);
	}

	virtual FReply OnDragOver(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override
	{
		UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
		return Inner->OnDragOver(Geometry, InputEvent);
	}

	virtual bool OnDragLeave(const FDragDropEvent& InputEvent) override
	{
		UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
		return Inner->OnDragLeave(InputEvent);
	}

	virtual FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override
	{
		UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
		return Inner->OnDrop(Geometry, InputEvent);
	}

private:
	TUniquePtr<UE::Editor::DataStorage::Widgets::FTableViewerWidgetDropHandler> Inner;
	UE::Editor::DataStorage::RowHandle ScopeRow;
};
} // namespace EntityPrefabToolkitLocals

void FEntityPrefabToolkit::CreateHierarchyViewer()
{
	using namespace UE::Editor::DataStorage::Queries;

	TSharedRef<QueryStack::FQueryNode> QueryNode =
		MakeShared<QueryStack::FQueryNode>(*DataStorage, 
		Select()
		.Where()
			.Any<FEntityTag, FEntityComponentTag, FPrefabRemovedEntityTag, FPrefabRemovedComponentColumn>()
			.None<FHideRowFromUITag>()
		.Compile());

	// A hierarchy change (e.g drag n drop) currently causes a topology change because of the addition of the hierarchy change tag, so 
	// refresh on update picks up that and correctly refreshes the UI. We might need to revisit if that changes with TEDS Relations in the future.
	TSharedRef<QueryStack::FRowQueryResultsNode> QueryResultsNode =
		MakeShared<QueryStack::FRowQueryResultsNode>(*DataStorage,
			QueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);

	// Then we add a node to filter out entities/components that don't belong to our world
	PrefabEditorWorldNode =
		MakeShared<EntityPrefabToolkitLocals::FPrefabEditorWorldNode>(DataStorage, QueryResultsNode, AdvancedPreviewScene->GetWorld());

	// Then we add a node to filter the remaining rows by verse read access based on the current editor scope
	VerseAccessNode = MakeShared<QueryStack::FRowFilterNode>(DataStorage, PrefabEditorWorldNode,
		UE::EntityEditor::AccessSpecifier::MakeHierarchyAccessFilter(*DataStorage, PrefabEditorScopeRow));

	// Using the Teds Outliner Purpose for matching customization for now
	IUiProvider::FPurposeID CellPurposeId = IUiProvider::FPurposeInfo("PrefabEditor", "Outliner", NAME_None).GeneratePurposeID();
	IUiProvider::FPurposeID HeaderPurposeId = IUiProvider::FPurposeInfo("PrefabEditor", "Header", NAME_None).GeneratePurposeID();

	TSharedPtr<IHierarchyViewerDataInterface> HierarchyData = MakeShared<FHierarchyViewerData>(*DataStorage, DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName));

	// Whether a row is hidden depends on the rows above it, so a reparent can change what the preview marks or hides
	HierarchyData->OnHierarchyChangedEvent().AddSPLambda(this, [this](FTedsRowHandle) -> void
	{
		if (LastAccessPreview.IsPreviewActive())
		{
			bVerseAccessNeedsRefresh = true;
		}
	});

	// General queries used for basic filters, add here so they are only added once and their lifetime 
	// can be managed by the prefab editor (since SetupQueries runs PostInit)
	PrefabColumnQueryHandle = DataStorage->RegisterQuery(
	Select()
		.Where(TColumn<FPrefabColumn>())
	.Compile());

	AlertColumnsQueryHandle = DataStorage->RegisterQuery(
	Select()
		.Where(TColumn<FTedsAlertColumn>() || TColumn<FTedsChildAlertColumn>())
	.Compile());
	
	TArray<TSharedPtr<FTedsFilter>> Filters;
	CreateFilters(Filters);
	TArray<TSharedPtr<FTedsCompositeHierarchyViewerOption>> Options;
	// Adds a "Show" toggle that reads/writes a boolean field on UEntityPrefabEditorSettings and applies the value to the filter node.
	auto AddShowToggle = [&Options](FText Label, FText Tooltip, bool UEntityPrefabEditorSettings::* SettingField, TFunction<void(bool)> ApplyToFilter) -> TSharedRef<FTedsCompositeHierarchyViewerOption>
	{
		const bool bInitialIsVisible = GetDefault<UEntityPrefabEditorSettings>()->*SettingField;

		TSharedRef<FTedsCompositeHierarchyViewerOption> Option = MakeShared<FTedsCompositeHierarchyViewerOption>(
			MoveTemp(Label),
			MoveTemp(Tooltip),
			FTedsCompositeHierarchyViewerOption::EOptionCategories::Show,
			bInitialIsVisible);

		ApplyToFilter(bInitialIsVisible);

		Option->OnToggle().AddLambda([SettingField, ApplyToFilter = MoveTemp(ApplyToFilter)](bool bShow)
		{
			if (UEntityPrefabEditorSettings* const Settings = GetMutableDefault<UEntityPrefabEditorSettings>())
			{
				Settings->*SettingField = bShow;
				Settings->SaveConfig();
			}
			ApplyToFilter(bShow);
		});

		Options.Add(Option);
		return Option;
	};

	TSharedRef<FTedsCompositeHierarchyViewerOption> ShowComponentsOption = AddShowToggle(
		LOCTEXT("ShowComponents", "Show Components"),
		LOCTEXT("ShowComponentsToolTip", "Show components in the TEDS outliner"),
		&UEntityPrefabEditorSettings::bShowComponentsInOutliner,
		[this](bool)
		{
			PrefabEditorWorldNode->RefreshVisibility();
		});

	AddShowToggle(
		LOCTEXT("ShowRemovedEntities", "Show Removed Entities"),
		LOCTEXT("ShowRemovedEntitiesToolTip", "Show ghost rows for entities removed from this prefab instance."),
		&UEntityPrefabEditorSettings::bShowRemovedEntitiesInOutliner,
		[this](bool)
		{
			PrefabEditorWorldNode->RefreshVisibility();
		});

	TSharedRef<FTedsCompositeHierarchyViewerOption> ShowRemovedComponentsOption = AddShowToggle(
		LOCTEXT("ShowRemovedComponents", "Show Removed Components"),
		LOCTEXT("ShowRemovedComponentsToolTip", "Show ghost rows for components removed from this prefab instance."),
		&UEntityPrefabEditorSettings::bShowRemovedComponentsInOutliner,
		[this](bool)
		{
			PrefabEditorWorldNode->RefreshVisibility();
		});

	// Removed components should be auto-hidden when normal component visibility is toggled off
	ShowComponentsOption->OnToggle().AddLambda([ShowRemovedComponentsOption](bool bShow)
	{
		// Users are allowed to manually re-enable them while components are disabled if desired
		if (!bShow && ShowRemovedComponentsOption->IsActive())
		{
			ShowRemovedComponentsOption->ToggleIsActive();
		}
	});

	// Shared with the level editor's Scene Graph outliner through USceneGraphEditorSettings. The hierarchy viewer's widget row tag is synced in
	// response to USceneGraphEditorSettings::OnSettingChanged once the viewer is created below.
	TSharedRef<FTedsCompositeHierarchyViewerOption> ShowEntityGuidsOption = MakeShared<FTedsCompositeHierarchyViewerOption>(
		LOCTEXT("ShowEntityGuids", "Show Entity GUIDs"),
		LOCTEXT("ShowEntityGuidsToolTip", "Show the GUID suffix of entity names in the outliner."),
		FTedsCompositeHierarchyViewerOption::EOptionCategories::Show,
		GetDefault<USceneGraphEditorSettings>()->bShowEntityGuidsInOutliner);
	
	ShowEntityGuidsOption->OnToggle().AddLambda([](bool bShow)
	{
		USceneGraphEditorSettings* Settings = GetMutableDefault<USceneGraphEditorSettings>();
		// The option is re-synced when the setting is changed elsewhere, don't save and broadcast again in that case
		if (Settings->bShowEntityGuidsInOutliner != bShow)
		{
			Settings->bShowEntityGuidsInOutliner = bShow;
			Settings->SaveConfig();

			// Broadcasts USceneGraphEditorSettings::OnSettingChanged so every outliner showing entities can update
			FPropertyChangedEvent PropertyChangedEvent(USceneGraphEditorSettings::StaticClass()->FindPropertyByName(
				GET_MEMBER_NAME_CHECKED(USceneGraphEditorSettings, bShowEntityGuidsInOutliner)));
			Settings->PostEditChangeProperty(PropertyChangedEvent);
		}
	});
	
	Options.Add(ShowEntityGuidsOption);

	const bool bInitialShowParentRowsWhenFiltered = GetDefault<UEntityPrefabEditorSettings>()->bShowParentRowsWhenFiltered;
	{
		TSharedPtr<FTedsCompositeHierarchyViewerOption> ShowParentRowsWhenFilteredOption = MakeShared<FTedsCompositeHierarchyViewerOption>(
			LOCTEXT("ShowParentRowsWhenFiltered", "Show Parent Rows When Filtered"),
			LOCTEXT("ShowParentRowsWhenFilteredToolTip", "Show the parent hierarchy of rows even if they were searched or filtered out."),
			FTedsCompositeHierarchyViewerOption::EOptionCategories::Hierarchy,
			bInitialShowParentRowsWhenFiltered);
		
		ShowParentRowsWhenFilteredOption->OnToggle().AddSP(this, &FEntityPrefabToolkit::OnToggleShowFilteredParentHierarchy);

		Options.Add(ShowParentRowsWhenFilteredOption);
	}
	
	const bool bInitialExpandNewRows = GetDefault<UEntityPrefabEditorSettings>()->bExpandNewRows;
    {
    	TSharedPtr<FTedsCompositeHierarchyViewerOption> ExpandNewRowsOption = MakeShared<FTedsCompositeHierarchyViewerOption>(
    		LOCTEXT("ExpandNewRows", "Expand New Rows"),
    		LOCTEXT("ExpandNewRowsToolTip", "Expand any new rows that come into view."),
    		FTedsCompositeHierarchyViewerOption::EOptionCategories::Hierarchy,
    		bInitialExpandNewRows);
    	
    	ExpandNewRowsOption->OnToggle().AddSP(this, &FEntityPrefabToolkit::OnToggleExpandNewRows);

    	Options.Add(ExpandNewRowsOption);
    }

	TArray<TWeakObjectPtr<const UScriptStruct>> ColumnDescription = {
		FVisibleInEditorColumn::StaticStruct(),
		FTedsPrimaryPackageObjectTag::StaticStruct(),
		FTypedElementLabelColumn::StaticStruct(),
		FTypedElementClassTypeInfoColumn::StaticStruct(),
		FPrefabColumn::StaticStruct(),
		FTedsAlertColumn::StaticStruct(),
		FTedsChildAlertColumn::StaticStruct(),
		FTypedElementPackageReference::StaticStruct()
	};

	if (EntityPrefabToolkitLocals::UseFavoriteWidgets())
	{
		ColumnDescription.Add(FFavoriteTag::StaticStruct());
	}

	// Visibility toggling is a local view-state preference, not a prefab edit, so it stays interactive when in read-only mode
	TSharedPtr<FColumnMetaData> VisibilityColumnMetaData = MakeShared<FColumnMetaData>(FVisibleInEditorColumn::StaticStruct(), FColumnMetaData::EFlags::None);
	VisibilityColumnMetaData->AddImmutableData(IsReadOnlyExemptName, true);

	HierarchyViewer = SNew(STedsCompositeHierarchyViewer, HierarchyData)
		.Filters(Filters)
		.CommonSectionFilters({"Prefab", "AlertFilter", "light_component", "mesh_component", "particle_system_component", "sound_component"})
		.ShowFilteredParentHierarchy(bInitialShowParentRowsWhenFiltered)
		.Options(MoveTemp(Options))
		.StatusBarText(TAttribute<FText>::CreateSP(this, &FEntityPrefabToolkit::GetOutlinerStatusBarText))
		.OnModelChanged(this, &FEntityPrefabToolkit::OnModelChanged)
		.HierarchyViewerArgs(SHierarchyViewer::FArguments()
			.AllNodeProvider(VerseAccessNode)
			.TableViewerIdentifier(OutlinerTabID) // This will change to be the Prefab's ID post init
			.Columns(ColumnDescription)
			.PrimaryColumn(FTypedElementLabelColumn::StaticStruct()) // The expander arrow should show up on the label column
			// Label column is editable but CanRenameEntity rules are applied inside FOutlinerEntityTextWidgetConstructor
			// A read-only prefab forces this non-mutable regardless, via the SetReadOnly() call in PostInitAssetEditor()
			.ColumnMetaData({
				MakeShared<FColumnMetaData>(FTypedElementLabelColumn::StaticStruct(), FColumnMetaData::EFlags::IsMutable),
				VisibilityColumnMetaData
			})
			.CellWidgetPurpose(CellPurposeId)
			.HeaderWidgetPurpose(HeaderPurposeId)
			.OnSelectionChanged(SHierarchyViewer::FOnSelectionChanged::CreateSP(this, &FEntityPrefabToolkit::OnHierarchyViewerSelectionChanged))
			.PersistUIRowsOnClose(EntityPrefabToolkitLocals::PersistTedsUIRowsInPrefabEditor())
			.GetCustomTableViewerRowMapping(TableViewerUtils::FGetTableViewerRowMapping::CreateSP(this, &FEntityPrefabToolkit::GetHierarchyViewerCustomMapping))
			.ExpandNewRows(bInitialExpandNewRows)
			.ListSelectionMode(EntityPrefabToolkitLocals::CVarUseMultiSelectInEntityPrefabEditor->GetBool() ? ESelectionMode::Multi : ESelectionMode::Single)
			.AllowInvisibleItemSelection(true)
			.AllowDragToScroll(true)
			.ShowWires(true)
			// Every row tracks hover (FTedsWidgetHoveredTag on its UI row, which references the row's item), so hovered entities can be found by query
			.ConditionalUIRowTags(UE::Editor::DataStorage::FTedsConditionalUIRowTags().Add({ FTedsTrackHoverTag::StaticStruct() },
				[](const UE::Editor::DataStorage::ICoreProvider&, UE::Editor::DataStorage::RowHandle) { return true; })));

	HierarchyViewer->SetDropHandler(MakeUnique<EntityPrefabToolkitLocals::FEntityPrefabHierarchyDropHandler>(HierarchyViewer, GetEditorModeManager().GetEditorSelectionSet(), PrefabEditorScopeRow));

	// Bind widget row columns for UI actions like context menus and double clicks
	const RowHandle WidgetRow = HierarchyViewer->GetWidgetRowHandle();

	DataStorage->AddColumn<FTableViewerRenameSelectionColumn>(WidgetRow);

	// The outliner's widgets find the prefab editor's scope, and the access preview on it, through the outliner's widget row
	if (DataStorage->IsRowAvailable(PrefabEditorScopeRow))
	{
		DataStorage->CreateRelation(DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow, PrefabEditorScopeRow);
	}

	// Entity label widgets hide their GUID suffix while the hierarchy viewer's widget row has FHideEntityGuidsTag
	auto ApplyShowEntityGuids = [DataStorage = DataStorage, WidgetRow, WeakShowEntityGuidsOption = ShowEntityGuidsOption.ToWeakPtr()]()
	{
		const bool bShow = GetDefault<USceneGraphEditorSettings>()->bShowEntityGuidsInOutliner;
		if (DataStorage->IsRowAvailable(WidgetRow))
		{
			if (bShow)
			{
				DataStorage->RemoveColumn<FHideEntityGuidsTag>(WidgetRow);
			}
			else
			{
				DataStorage->AddColumn<FHideEntityGuidsTag>(WidgetRow);
			}
		}
		if (TSharedPtr<FTedsCompositeHierarchyViewerOption> ShowEntityGuidsOptionPin = WeakShowEntityGuidsOption.Pin();
			ShowEntityGuidsOptionPin && ShowEntityGuidsOptionPin->IsActive() != bShow)
		{
			ShowEntityGuidsOptionPin->ToggleIsActive();
		}
	};
	
	ApplyShowEntityGuids();
	
	GetMutableDefault<USceneGraphEditorSettings>()->OnSettingChanged().AddSPLambda(this,
		[ApplyShowEntityGuids](UObject*, FPropertyChangedEvent& PropertyChangedEvent)
		{
			const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();
			if (PropertyName.IsNone() || PropertyName == GET_MEMBER_NAME_CHECKED(USceneGraphEditorSettings, bShowEntityGuidsInOutliner))
			{
				ApplyShowEntityGuids();
			}
		});

	TWeakPtr<FEntityPrefabToolkit> EntityPrefabEditorPtr = StaticCastSharedRef<FEntityPrefabToolkit>(AsShared());
	
	if (FWidgetContextMenuColumn* ContextMenuColumn = DataStorage->GetColumn<FWidgetContextMenuColumn>(WidgetRow))
	{
		ContextMenuColumn->OnContextMenuOpening = MakeShared<FOnContextMenuOpening>();
		ContextMenuColumn->OnContextMenuOpening->BindLambda([EntityPrefabEditorPtr]() -> TSharedPtr<SWidget>
		{
			if (TSharedPtr<FEntityPrefabToolkit> EntityPrefabEditorPin = EntityPrefabEditorPtr.Pin())
			{
				UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(EntityPrefabEditorPin->PrefabEditorScopeRow);

				FToolMenuContext ToolMenuContext = EntityPrefabEditorPin->MakeContextMenuContext(/*ClickInfo=*/ nullptr);
	    
	            TSharedPtr<SWidget> MenuWidget = UToolMenus::Get()->GenerateWidget(FEntityPrefabEditorContextMenu::GetContextMenuName(), ToolMenuContext);
	            MenuWidget->AddMetadata<FTagMetaData>(MakeShared<FTagMetaData>(FEntityPrefabEditorContextMenu::GetContextMenuName()));
	            return MenuWidget;
			}
			return SNullWidget::NullWidget;
		});
	}
	if (FWidgetDoubleClickedColumn* DoubleClickedColumn = DataStorage->GetColumn<FWidgetDoubleClickedColumn>(WidgetRow))
	{
		DoubleClickedColumn->OnMouseButtonDoubleClick = MakeShared<FWidgetDoubleClickedColumn::FOnMouseButtonDoubleClick>();
		DoubleClickedColumn->OnMouseButtonDoubleClick->BindLambda([EntityPrefabEditorPtr](FTedsRowHandle Row)
		{
			if (TSharedPtr<FEntityPrefabToolkit> EntityPrefabEditorPin = EntityPrefabEditorPtr.Pin())
			{
				// It is safe to assume that the item we are double clicking on is selected
				EntityPrefabEditorPin->FocusOnSelection();
			}
		});
	}
}

void FEntityPrefabToolkit::GetHierarchyViewerCustomMapping(const FName& InHierarchyId, const UE::Editor::DataStorage::RowHandle InRow, UE::Editor::DataStorage::FMapKey& OutMapKey) const
{
	using namespace UE::Editor::DataStorage;
	if (DataStorage)
	{
		const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(InRow);
		const FTypedElementLabelColumn* LabelColumn = DataStorage->GetColumn<FTypedElementLabelColumn>(InRow);
    	
		if (LabelColumn && ObjectColumn && ObjectColumn->Object.IsValid())
		{
			// Entities need a name that is unique for each instance across both re-instancing and renaming for.
			// To achieve the former (unique per instance) we use the asset path of the containing prefab so two different instances of an entity
			// in two different prefabs are uniquely identifiable.
			// To achieve the latter (unique across re-instance+rename) we use the suffix part of the entity name which is stable and does not change
			UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
			FSoftObjectPath ObjectPath = FSoftObjectPath::ConstructFromObject(ObjectColumn->Object.Get());
    		
			if(const FUObjectIdNameColumn* IdNameColumn = DataStorage->GetColumn<FUObjectIdNameColumn>(InRow))
		{
				if (UE::EntityNameHelpers::ParseUniversallyUniqueObjectName(IdNameColumn->IdName, &Result))
			{
					OutMapKey = FMapKey(FString::Printf(TEXT("%s:%s"),
								*ObjectPath.GetAssetPath().ToString(),
								*LabelColumn->Label.Mid(Result.SuffixIndex)));
					return;
				}
			}
    		
			// If we can't get the GUID, just use the ObjectPath instead (since the root prefab can't rename in the outliner,
			// it shouldn't need it to persist row data and should expand when seen as a new prefab if renamed elsewhere)
			OutMapKey = FMapKey(ObjectPath);
		}
	}
	// Default to data row mapping if some other object by keeping the OutMapKey unset
}

void FEntityPrefabToolkit::RefreshOutlinerAccessPreview()
{
	if (VerseAccessNode)
	{
		VerseAccessNode->ForceRefresh();
	}

	if (!DataStorage || MarkOutlinerForAccessPreviewActivationName.IsNone())
	{
		return;
	}

	// Re-check the access preview marks on the outliner's built cells
	DataStorage->ActivateQueries(MarkOutlinerForAccessPreviewActivationName);
}

void FEntityPrefabToolkit::RefreshVerseAccessViews()
{
	RefreshOutlinerAccessPreview();

	// Preview hides what the previewed path can't see, so it can't stay selected. The root is never hidden.
	if (IsSelectionHiddenByAccessPreview())
	{
		SelectEntity(GetRootEntity());
	}
	else
	{
		// The subobject tree and details show and label by access too. A new selection rebuilds them anyway.
		SubobjectEditor->PrePotentialTargetChange();
		SubobjectEditor->UpdateTree();
		if (DetailsView)
		{
			DetailsView->ForceRefresh();
		}
	}
}

bool FEntityPrefabToolkit::IsSelectionHiddenByAccessPreview() const
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !LastAccessPreview.IsPreviewActive() || LastAccessPreview.Visualization != EVerseAccessPreviewVisualization::Preview)
	{
		return false;
	}

	auto IsHidden = [this](const UObject* Object) -> bool
	{
		const FTedsRowHandle Row = DataStorage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Object));
		return DataStorage->IsRowAvailable(Row)
			&& !UE::EntityEditor::AccessSpecifier::GetAccessPreviewDecision(*DataStorage, PrefabEditorScopeRow, Row, LastAccessPreview).bAllowed;
	};
	for (const TWeakObjectPtr<verse::entity>& Entity : QuerySelectedEntities())
	{
		if (Entity.IsValid() && IsHidden(Entity.Get()))
		{
			return true;
		}
	}
	for (const TWeakObjectPtr<verse::component>& Component : QuerySelectedComponents())
	{
		if (Component.IsValid() && IsHidden(Component.Get()))
		{
			return true;
		}
	}
	return false;
}

void FEntityPrefabToolkit::OnModelChanged()
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !HierarchyViewer.IsValid() || !VerseAccessNode)
	{
		return;
	}

	const FRowHandleArrayView TotalRows = VerseAccessNode->GetRows();
	OutlinerTotalItemCount = TotalRows.Num();
	OutlinerVisibleCount = HierarchyViewer->GetVisibleRowCount();
	OutlinerSelectedCount = HierarchyViewer->GetSelectedRowCount();

	// Visible vs total mismatch implies a search/filter is narrowing the view. We can skip evaluating the
	// number of prefabs and entities since they will not display on the count widget
	if (OutlinerVisibleCount < OutlinerTotalItemCount)
	{
		return;
	}

	// We could potentially go through Storage->FilterRowsBy() but it's faster to be able to combine checks and loop only once
	OutlinerPrefabCount = 0;
	OutlinerEntityCount = 0;
	for(const RowHandle Row : TotalRows)
	{
		if (DataStorage->HasColumns<FEntityTag>(Row))
		{
			if (DataStorage->HasColumns<FPrefabColumn>(Row))
			{
				OutlinerPrefabCount++;
			}
			else
			{
				OutlinerEntityCount++;
			}
		}
	}
}

FText FEntityPrefabToolkit::GetOutlinerStatusBarText() const
{
	if (OutlinerTotalItemCount == 0)
	{
		return FText::GetEmpty();
	}
	
	if (OutlinerVisibleCount < OutlinerTotalItemCount)
	{
		if (OutlinerVisibleCount == 0)
		{
			return FText::Format(
				LOCTEXT("OutlinerStatus_NoMatching", "No matching items ({0} total)"), OutlinerTotalItemCount);
		}

		if (OutlinerSelectedCount > 0)
		{
			return FText::Format(
				LOCTEXT("OutlinerStatus_ShowingOfSelected", "Showing {0} of {1} {1}|plural(one=item,other=items) ({2} selected)"),
				OutlinerVisibleCount, OutlinerTotalItemCount, OutlinerSelectedCount);
		}

		return FText::Format(
			LOCTEXT("OutlinerStatus_ShowingOf", "Showing {0} of {1} {1}|plural(one=item,other=items)"),
			OutlinerVisibleCount, OutlinerTotalItemCount);
	}
	
	if (OutlinerSelectedCount > 0)
	{
		return FText::Format(LOCTEXT("OutlinerStatus_TotalCountWithSelected", 
		"{0} {0}|plural(one=item,other=items): {1} {1}|plural(one=prefab,other=prefabs), {2} {2}|plural(one=entity,other=entities) ({3} selected)"),
		OutlinerTotalItemCount, OutlinerPrefabCount, OutlinerEntityCount, OutlinerSelectedCount);
	}
	
	return FText::Format(LOCTEXT("OutlinerStatus_TotalCount", 
		"{0} {0}|plural(one=item,other=items): {1} {1}|plural(one=prefab,other=prefabs), {2} {2}|plural(one=entity,other=entities)"),
		OutlinerTotalItemCount, OutlinerPrefabCount, OutlinerEntityCount);
}

void FEntityPrefabToolkit::OnToggleShowFilteredParentHierarchy(bool bInShowParentRowsWhenFiltered) const
{
	if (UEntityPrefabEditorSettings* const Settings = GetMutableDefault<UEntityPrefabEditorSettings>())
	{
		Settings->bShowParentRowsWhenFiltered = bInShowParentRowsWhenFiltered;
		Settings->SaveConfig();
	}

	if (HierarchyViewer)
	{
		HierarchyViewer->OnToggleShowFilteredParentHierarchy();
	}
}

void FEntityPrefabToolkit::OnToggleExpandNewRows(bool bInExpandNewRows) const
{
	if (UEntityPrefabEditorSettings* const Settings = GetMutableDefault<UEntityPrefabEditorSettings>())
	{
		Settings->bExpandNewRows = bInExpandNewRows;
		Settings->SaveConfig();
	}

	if (HierarchyViewer)
	{
		HierarchyViewer->OnToggleExpandNewRows();
	}
}

void FEntityPrefabToolkit::ExpandWithParentsInOutliner(verse::entity* Entity)
{
	using namespace UE::Editor::DataStorage;

	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!ensure(Compatibility && Storage && IsValid(Entity)))
	{
		return;
	}

	RowHandle Row = Compatibility->FindRowWithCompatibleObject(Entity);
	if (!ensure(Row != InvalidRowHandle))
	{
		return;
	}

	if (ensure(HierarchyViewer))
	{
		HierarchyViewer->ExpandWithParents(Row);
	}
}

void FEntityPrefabToolkit::CreateFilters(TArray<TSharedPtr<UE::Editor::DataStorage::FTedsFilter>>& OutArray)
{
	if (DataStorage)
	{
		using namespace UE::Editor::DataStorage::Queries;

		TSharedRef<FFilterCategory> NativeFiltersCategory = MakeShared<FFilterCategory>(LOCTEXT("NativeComponentFilters", "Native Components"), LOCTEXT("NativeComponentsFiltersTooltip", "Filter by native component types"));
		TSharedRef<FFilterCategory> CustomFiltersCategory = MakeShared<FFilterCategory>(LOCTEXT("CustomComponentFilters", "Custom Components"), LOCTEXT("CustomComponentsFiltersTooltip", "Filter by custom component types"));

		RowHandle ComponentClassRow = DataStorage->LookupMappedRow(UE::Editor::DataStorage::TypeInfo::TypeMappingDomain, FMapKey(verse::component::StaticClass()));

		const RelationTypeHandle TypeRelation = DataStorage->FindRelationType(TypeInfo::TypeInheritsFromRelationName);

		if (DataStorage->IsRowAvailable(ComponentClassRow) && DataStorage->IsValidRelationType(TypeRelation))
		{
			auto CreateFilter = [this, &OutArray, &NativeFiltersCategory, &CustomFiltersCategory](RowHandle TypeRow, RowHandle, int32)
				{
					// Instance rows inherit from their class row as well; only type rows describe a component class.
					if (!DataStorage->HasColumns<UE::Editor::DataStorage::FTypeInfoTag>(TypeRow))
					{
						return;
					}
					if (const FTypedElementClassTypeInfoColumn* ClassTypeInfoColumn = DataStorage->GetColumn<FTypedElementClassTypeInfoColumn>(TypeRow))
					{
						if (const UClass* ClassTypeInfo = ClassTypeInfoColumn->TypeInfo.Get())
						{
							if (const TSubclassOf<verse::component> VerseSubclass = const_cast<UClass*>(ClassTypeInfo))
							{
								// Return if the component is an asset child (mesh, particle, sound, etc.) These will congest the filters list
								if (FAssetComponentHelpers::IsAssetComponentChildClass(VerseSubclass))
								{
									return;
								}

								const FString VersePathDomain = VerseSubclass->GetVersePath().GetVerseDomain();
								TSharedPtr<FFilterCategory>	FilterCategory = EntityPrefabToolkitLocals::EpicInternalPrefixes.Contains(VersePathDomain) ? NativeFiltersCategory : CustomFiltersCategory;
						
								OutArray.Add(MakeShared<FTedsFilter>(
									ClassTypeInfo->GetFName(), 
									ClassTypeInfo->GetDisplayNameText(),
									FText::Format(LOCTEXT("ComponentFilterToolTip", "Filters for Entities and Prefabs with the component '{0}'"), ClassTypeInfo->GetDisplayNameText()),
									FName(),
									FilterCategory,
									[VerseSubclass](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementUObjectColumn& Column)
										{
											if(UObject* Object = Column.Object.Get(); Object != nullptr && VerseSubclass != nullptr)
											{
												// If the row is an entity/prefab and contains the component
												if (const verse::entity* Entity = Cast<verse::entity>(Object))
												{
													return Entity->HasComponentOfType(VerseSubclass);
												}
												// If the row is a component and is the type specified return true, but if none of the above, return false
												return Object->IsA(VerseSubclass);
											}
											return false;
										}));
							}
						}
					}
				};
			DataStorage->TraverseDescendants(TypeRelation, ComponentClassRow, CreateFilter);
		}

		// Common 'Other Filters' 
		OutArray.Add(MakeShared<FTedsFilter>(
			"Prefab", 
			LOCTEXT("PrefabFilterDisplayName", "Prefab"), 
			LOCTEXT("PrefabFilterToolTip", "Filters for Prefabs"), 
			FName(), 
			nullptr,
			PrefabColumnQueryHandle));
		OutArray.Add(MakeShared<FTedsFilter>(
			"AlertFilter", 
			LOCTEXT("AlertFilterDisplayName", "Has Alert"), 
			LOCTEXT("AlertFilterTooltip", "Filters for entities with an alert"), 
			FName(),
			nullptr,
			AlertColumnsQueryHandle));
	}
}

#undef LOCTEXT_NAMESPACE
