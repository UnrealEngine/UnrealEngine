// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabToolkit.h"

#include "AssetEditorModeManager.h"
#include "Columns/EntityEditorWidgetColumns.h" // FHideEntityGuidsTag
#include "Columns/EntityIdentificationColumns.h" // FEntityTag
#include "Columns/VerseAccessSpecifierColumns.h"
#include "Columns/WidgetDecoratorColumns.h" // FTedsTrackHoverTag
#include "EditorViewportCommands.h"
#include "EditorViewportTabContent.h"
#include "MeshEntityComponent.h"
#include "ScopedTransaction.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "ToolMenus.h"
#include "EntityPrefabEditorContextMenu.h"
#include "EntityPrefabEditorMenuContext.h"
#include "EntityPrefabEditorViewportClient.h"
#include "EntityPrefabEditorSettings.h"
#include "EntityPrefabThumbnailRenderer.h"
#include "EntityPrefabViewportLayoutEntity.h"
#include "EntityPrefabViewportTabContent.h"
#include "PrefabEditorViewportPrivateColumns.h"
#include "PrefabEditorViewportPurpose.h"
#include "PrefabEditorViewportCapabilityColumns.h"
#include "PrefabEditorViewportContextColumns.h"
#include "PrefabEditorViewportLocalCapabilityColumns.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathRegistry.h"
#include "Viewports.h"
#include "Widgets/Docking/SDockTab.h"
#include "SEntityPrefabViewport.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Entity.h"
#include "EntityDetails.h"
#include "EntityProxyActor.h"
#include "EntityDetailsFilter.h"
#include "EntityElementPrefabEditorSelectionCustomization.h"
#include "ComponentElementPrefabEditorSelectionCustomization.h"
#include "EntityProxyActorElementSelectionCustomization.h"
#include "EntityTypedElementSupport.h"
#include "Framework/Commands/GenericCommands.h"
#include "ISCSEditorUICustomization.h"
#include "LevelEditor.h"
#include "LevelEntity.h"
#include "SceneGraphEditorSettings.h"
#include "SceneGraphEditorUIUtil.h"
#include "AccessSpecifier/VerseAccessPreview.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphSubobjectEditorUtil.h"
#include "SceneGraphUtil.h"
#include "SSubobjectBlueprintEditor.h"
#include "TedsAlertColumns.h"
#include "TedsFilter.h"
#include "TedsQueryNode.h"
#include "TedsRowHandleSortNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "TedsTypeInfoUtils.h"
#include "Algo/AllOf.h"
#include "Algo/RemoveIf.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "SimulationEntity.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Framework/TypedElementCommonActions.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "HAL/PlatformApplicationMisc.h"
#include "TransformEntityComponent.h"
#include "Columns/SlateDelegateColumns.h"
#include "Components/AssetComponentHelpers.h"
#include "Editor/Transactor.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Widgets/Composite/STedsCompositeHierarchyViewer.h"
#include "Widgets/TableViewerWidgetDropHandler.h"
#include "AdvancedPreviewSceneModule.h"
#include "Elements/Actor/ActorElementData.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "TedsEditorCompatibility/Public/Factories/TedsEditorHierarchyFactory.h"
#include "Widgets/TableViewerWidgetDropHandler.h"
#include "Tools/DefaultEdMode.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "EditorInteractiveGizmoManager.h"
#include "EntityNameHelpers.h"
#include "ViewportInteractions/ViewportClickInteraction.h"
#include "ViewportInteractions/ViewportInteractionsUtilities.h"
#include "Engine/Blueprint.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/SInvalidationPanel.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Containers/VersePath.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityPrefab.h"
#include "EntityPrefabVersePathRow.h"
#include "VerseVM/VVMVerseClass.h"
#include "Widgets/SVerseAccessSpecifierCombo.h"
#include "Widgets/SVerseScopeGrantsList.h"
#include "Widgets/VerseAccessPreviewWidgets.h"

DEFINE_LOG_CATEGORY_STATIC(LogEntityPrefabToolkit, Log, All);

#define LOCTEXT_NAMESPACE "EntityPrefabToolkit"

const FName FEntityPrefabToolkit::OutlinerTabID(TEXT("EntityPrefabToolkit_Outliner"));
const FName FEntityPrefabToolkit::PreviewSettingsTabID(TEXT("EntityPrefabToolkit_PreviewSettings"));
const FName FEntityPrefabToolkit::ClassSettingsTabID(TEXT("EntityPrefabToolkit_ClassSettings"));
const FName FEntityPrefabToolkit::PreviewAccessTabID(TEXT("EntityPrefabToolkit_PreviewAccess"));

namespace EntityPrefabToolkitLocals
{
	TAutoConsoleVariable<bool> CVarUseMultiSelectInEntityPrefabEditor(
		TEXT("EntityEditor.AllowMultiSelectInPrefabEditor"),
		true,
		TEXT("If true, allows the entity editor for prefab assets to use multiple selection."));

	TAutoConsoleVariable<bool> CVarPersistTedsUIRowsInPrefabEditor(
		TEXT("EntityEditor.PersistTedsUIRowsInPrefabEditor"),
		true,
		TEXT("If true, the TEDS Hierarchy Viewer will not remove the Row Widget UI Rows when the Prefab Editor is closed and persist them throughout the editor session."));

	TAutoConsoleVariable<bool> CVarDisconnectLevelEditorHooksInPrefabEditor(
		TEXT("EntityEditor.DisconnectLevelEditorHooks"),
		true,
		TEXT("Disconnects the legacy level editor hooks in the prefab editor.  It appears these shouldn't exist. CVar to enable back just in case"));

	TAutoConsoleVariable<bool> CVarFocusTargetsSubtree(
		TEXT("EntityEditor.FocusTargetsSubtree"),
		true,
		TEXT("When focusing on selection in prefab editor, whether to focus on the individual selected entity, or its entire subtree."));

	TAutoConsoleVariable<float> CVarFocusPointExtents(
		TEXT("EntityEditor.FocusPointExtents"),
		200.f,
		TEXT("When focusing on a point (e.g., an entity without a mesh), the target box will be given extents of this size."));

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

	bool HaveSingleElementSelection(const TArray<TWeakObjectPtr<verse::entity>>& Selection)
	{
		return Selection.Num() == 1 && Selection[0].IsValid();
	}

	bool ComponentsHaveCommonEntity(const TArray<TWeakObjectPtr<verse::component>>& Selection, verse::entity*& OutCommonEntity)
	{
		OutCommonEntity = nullptr;

		for (const TWeakObjectPtr<verse::component>& WeakComponentPtr : Selection)
		{
			if (!WeakComponentPtr.IsValid())
			{
				OutCommonEntity = nullptr;
				return false;
			}

			if (const TStrongObjectPtr<const verse::component> Component = WeakComponentPtr.Pin())
			{
				verse::entity* const Entity = Component->GetEntity();
				if (OutCommonEntity && Entity != OutCommonEntity)
				{
					OutCommonEntity = nullptr;
					return false;
				}
				OutCommonEntity = Entity;
			}
		}
		return (OutCommonEntity != nullptr);
	}

	// Adds the entities to delete, and their parents to reselect afterwards.
	void GatherEntitiesToDelete(TConstArrayView<TWeakObjectPtr<verse::entity>> Entities, TArray<FTypedElementHandle>& OutElements, TArray<TWeakObjectPtr<verse::entity>>& OutReselectAnchors)
	{
		for (const TWeakObjectPtr<verse::entity>& EntityPtr : Entities)
		{
			const verse::entity* Entity = EntityPtr.Get();
			if (!Entity)
			{
				continue;
			}

			const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate=*/ false);
			if (Handle.IsSet())
			{
				OutElements.Add(Handle);
				OutReselectAnchors.AddUnique(Entity->GetParentNative());
			}
		}
	}

	// Adds the components to delete, and their owner entities to reselect afterwards.
	void GatherComponentsToDelete(TConstArrayView<TWeakObjectPtr<verse::component>> Components, TArray<FTypedElementHandle>& OutElements, TArray<TWeakObjectPtr<verse::entity>>& OutReselectAnchors)
	{
		for (const TWeakObjectPtr<verse::component>& ComponentPtr : Components)
		{
			verse::component* Component = ComponentPtr.Get();
			verse::entity* Entity = Component ? Component->GetEntity() : nullptr;
			if (!Entity)
			{
				continue;
			}

			const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Component, /*bAllowCreate=*/ false);
			if (Handle.IsSet())
			{
				OutElements.Add(Handle);
				OutReselectAnchors.AddUnique(Entity);
			}
		}
	}

	class FTedsEditorModeManager : public FAssetEditorModeManager
	{
	public:
		FTedsEditorModeManager(FName SelectionSetName)
		{
			SelectionSet = NewObject<UTypedElementSelectionSet>(GetTransientPackage(), NAME_None, RF_Transactional);
			SelectionSet->SetNameForTedsIntegration(SelectionSetName);

			SelectionSet->RegisterInterfaceCustomizationByTypeName(
				NAME_Actor,
				MakeUnique<FEntityProxyActorElementSelectionCustomization>());

			SelectionSet->RegisterInterfaceCustomizationByTypeName(
				UE::EntityTypedElementSupport::NAME_Entity, 
				MakeUnique<FEntityElementPrefabEditorSelectionCustomization>(SelectionSetName));

			// Register selection customization for both verse::components and UComponents
			SelectionSet->RegisterInterfaceCustomizationByTypeName(
				NAME_Components,
				MakeUnique<FComponentElementPrefabEditorSelectionCustomization>());

			SelectionSet->RegisterInterfaceCustomizationByTypeName(
				UE::EntityTypedElementSupport::NAME_Component,
				MakeUnique<FComponentElementPrefabEditorSelectionCustomization>());

		}

		void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			FAssetEditorModeManager::AddReferencedObjects(Collector);

			Collector.AddReferencedObject(SelectionSet);
		}

		UTypedElementSelectionSet* GetEditorSelectionSet() const override
		{
			return SelectionSet.Get();
		}

	private:
		TObjectPtr<UTypedElementSelectionSet> SelectionSet;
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

	// A custom query stack node to filter out rows the current Verse editing scope cannot access
	class FVerseAccessNode : public UE::Editor::DataStorage::QueryStack::IRowNode
	{
	public:
		FVerseAccessNode(UE::Editor::DataStorage::ICoreProvider* InStorage, TSharedRef<IRowNode> InParent,
			UE::Editor::DataStorage::RowHandle InEditingContextRow)
			: Storage(InStorage)
			, Parent(MoveTemp(InParent))
			, EditingContextRow(InEditingContextRow)
		{
			UpdateRows();
		}

		virtual ~FVerseAccessNode() override = default;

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
			using namespace UE::EntityEditor::AccessSpecifier;

			// No preview if the editor's scope row is unavailable
			const TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> PublishedAccessPreview =
				GetAccessPreview(*Storage, EditingContextRow);
			const FVerseAccessPreviewColumn AccessPreview = PublishedAccessPreview.HasValue()
				? PublishedAccessPreview.GetValue()
				: FVerseAccessPreviewColumn();

			Rows.Empty();
			for (UE::Editor::DataStorage::RowHandle Row : Parent->GetRows())
			{
				if (UE::EntityEditor::AccessSpecifier::CanReachValueFieldFromScope(
					*Storage, EditingContextRow, Row, UE::EntityEditor::AccessSpecifier::EVisibleAs::OwnClass).bAllowed)
				{
					// Rows the previewed path can't see are left out in Preview, and their cells are marked as they're built in Mark.
					if (AccessPreview.Visualization == EVerseAccessPreviewVisualization::Preview
						&& !GetAccessPreviewDecision(*Storage, EditingContextRow, Row, AccessPreview).bAllowed)
					{
						continue;
					}
					Rows.Add(Row);
				}
			}
		}

		// Explicit, immediate re-filter called when something is known to have changed a row's Verse access verdict
		void RefreshVerseAccessFilter()
		{
			UpdateRows();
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
		// The prefab editor's scope row
		UE::Editor::DataStorage::RowHandle EditingContextRow;
		UE::Editor::DataStorage::FRowHandleArray Rows;
		RevisionId CachedParentRevision = TNumericLimits<RevisionId>::Max();
	};
}

//----------------------------------------------------------------------//
// FEntityPrefabToolkit
//----------------------------------------------------------------------//
FEntityPrefabToolkit::FEntityPrefabToolkit(UAssetEditor* InOwningAssetEditor, const FName& InWidgetsPurposeNamespace)
	: FBaseAssetToolkit(InOwningAssetEditor)
	, SelectionSetName(FString::Printf(TEXT("EntityPrefabEditor%p"), this))
{
	FPreviewScene::ConstructionValues PreviewSceneArgs;
	PreviewSceneArgs.AllowLumenPrimitiveTrackingInPreviewWorld(true);
	AdvancedPreviewScene = MakeShared<FAdvancedPreviewScene>(PreviewSceneArgs);

	// Apply small Z offset to not hide the grid
	constexpr float DefaultFloorOffset = 1.0f;
	AdvancedPreviewScene->SetFloorOffset(DefaultFloorOffset);

	// The default asset editor sky sphere currently writes to depth buffer in a scene capture, and is too close
	//  to be rejected in a depth-buffer-based placement fallback. We'll just make it not participate in scene captures.
	//  If we someday find a case where we do want it to participate (seems unlikely), we'll need to plumb its ID
	//  into the placement system for ignoring in the fallback.
	AdvancedPreviewScene->SetSkyHiddenInSceneCapture(true);

	DataStorage = UE::Editor::DataStorage::GetMutableDataStorageFeature<UE::Editor::DataStorage::ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);

	// Create scope row for Editor Scope Tree, parented to the current context
	if (DataStorage)
	{
		using namespace UE::Editor::DataStorage::Scope;
		PrefabEditorScopeRow = DataStorage->AddScopeRow(TEXT("Prefab Editor"));
		DataStorage->SetParentScope(PrefabEditorScopeRow, GetCurrentScope());

		FPrefabEditorWidgetsPurposeScopeInfo ScopeInfo;
		ScopeInfo.PurposeNamespace = InWidgetsPurposeNamespace == NAME_None ? UE::EntityPrefabEditor::ViewportPurposeNamespace : InWidgetsPurposeNamespace;
		DataStorage->SetScopeData<FPrefabEditorWidgetsPurposeScopeInfo>(PrefabEditorScopeRow, MoveTemp(ScopeInfo));
	}

	// Setup our default layout
	StandaloneDefaultLayout = FTabManager::NewLayout(FName("EntityPrefabEditorLayout_v2"))
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					// Beside the viewport, so the outliner and details stay in view while the preview settings change.
					FTabManager::NewStack()
					->SetSizeCoefficient(0.2f)
					->AddTab(PreviewAccessTabID, ETabState::ClosedTab)
				)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.7f)
					->AddTab(FBaseAssetToolkit::ViewportTabID, ETabState::OpenedTab)
					->SetHideTabWell(true)
				)
				->Split
				(
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->SetSizeCoefficient(0.3f)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.4f)
						->AddTab(OutlinerTabID, ETabState::OpenedTab)
						->AddTab(ClassSettingsTabID, ETabState::OpenedTab)
						->SetForegroundTab(OutlinerTabID)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.6f)
						->AddTab(DetailsTabID, ETabState::OpenedTab)
						->SetForegroundTab(DetailsTabID)
					)
				)
			)
		);
}

FEntityPrefabToolkit::~FEntityPrefabToolkit()
{
	// Clean up the scope rows. OnTabClosed isn't guaranteed to fire when the whole editor closes, so
	// make sure the details panel scope is removed here
	if (DataStorage)
	{
		if (DataStorage->IsRowAvailable(DetailsPanelScopeRow))
		{
			DataStorage->RemoveScopeRow(DetailsPanelScopeRow);
			DetailsPanelScopeRow = UE::Editor::DataStorage::InvalidRowHandle;
		}
		if (DataStorage->IsRowAvailable(PrefabEditorScopeRow))
		{
			DataStorage->RemoveScopeRow(PrefabEditorScopeRow);
			PrefabEditorScopeRow = UE::Editor::DataStorage::InvalidRowHandle;
		}
	}

	if (EntityPrefabToolkitLocals::CVarDisconnectLevelEditorHooksInPrefabEditor->GetBool() == false)
	{
		if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
		{
			LevelEditor->OnComponentsEdited().RemoveAll(this);
		}
	}
	if (OnActorSpawnedHandle.IsValid() && AdvancedPreviewScene && AdvancedPreviewScene->GetWorld())
	{
		AdvancedPreviewScene->GetWorld()->RemoveOnActorSpawnedHandler(OnActorSpawnedHandle);
		AdvancedPreviewScene->GetWorld()->RemoveOnActorDestroyedHandler(OnActorDestroyedHandle);
	}
	
	UE::SceneGraph::OnEntityProxyActorsToggled().RemoveAll(this);

	ClearSelection(); // Make sure we deselect all entities belonging to us in TEDS
	EditorModeManager->GetEditorSelectionSet()->OnChanged().RemoveAll(this);
	EditorModeManager->GetEditorSelectionSet()->OnPreChange().RemoveAll(this);

	ShutdownQueries();

	// Explicit teardown for the preview-world LevelEntity and SimulationEntity
	// actor rows so subsequent prefab opens do not relink to stale rows. 
	if (UE::EntityEditor::VerseFields::IsEnabled()
		&& AdvancedPreviewScene && AdvancedPreviewScene->GetWorld())
	{
		using namespace UE::Editor::DataStorage;
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage)
		{
			if (ICompatibilityProvider* Compat = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
			{
				UWorld* PreviewWorld = AdvancedPreviewScene->GetWorld();

				// Helper: destroy all Field rows owned by a given entity row, then
				// remove the entity's own compat row.
				auto DestroyFieldsAndRemoveEntity = [Storage, Compat](RowHandle EntityRow, auto* EntityActor)
				{
					UE::EntityEditor::VerseFields::RemoveFieldRowsOwnedBy(*Storage, EntityRow);
					Compat->RemoveCompatibleObjectExplicit(EntityActor);
				};

				if (ULevel* PersistentLevel = PreviewWorld->PersistentLevel)
				{
					if (ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(PersistentLevel))
					{
						const RowHandle EntityRow = Compat->FindRowWithCompatibleObject(LevelEntityActor);
						DestroyFieldsAndRemoveEntity(EntityRow, LevelEntityActor);
					}
				}
				if (ASimulationEntity* SimEntityActor = ASimulationEntity::GetSimulationEntityActor(PreviewWorld))
				{
					const RowHandle EntityRow = Compat->FindRowWithCompatibleObject(SimEntityActor);
					DestroyFieldsAndRemoveEntity(EntityRow, SimEntityActor);
				}
			}
		}
	}
}

void FEntityPrefabToolkit::SelectEntity(const verse::entity* Entity, ESelectionType SelectionType)
{
	FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
	SelectEntities(Handle.IsSet() ? MakeArrayView(&Handle, 1) : TArrayView<FTypedElementHandle>(), SelectionType);
}

void FEntityPrefabToolkit::SelectEntities(TArrayView<FTypedElementHandle> EntityHandles, ESelectionType SelectionType)
{
	if (UTypedElementSelectionSet* SelectionSet = GetEditorModeManager().GetEditorSelectionSet())
	{
		FTypedElementSelectionOptions Options;
		Options.SetNameForTEDSIntegration(GetTEDSSelectionSetName());

		if (EntityHandles.IsEmpty())
		{
			SelectionSet->ClearSelection(Options);
			return;
		}

		if (EntityPrefabToolkitLocals::CVarUseMultiSelectInEntityPrefabEditor->GetBool())
		{
			switch (SelectionType)
			{
			case ESelectionType::Append:
				SelectionSet->SelectElements(EntityHandles, Options);
				break;
			case ESelectionType::Replace:
				SelectionSet->SetSelection(EntityHandles, Options);
				break;
			case ESelectionType::Toggle:
				{
					TArray<FTypedElementHandle> SelectHandles;
					TArray<FTypedElementHandle> DeselectHandles;
					
					FTypedElementIsSelectedOptions IsSelectedOptions;
					IsSelectedOptions.SetNameForTEDSIntegration(GetTEDSSelectionSetName());
					for (const FTypedElementHandle& Handle : EntityHandles)
					{
						if (Handle)
						{
							if (SelectionSet->IsElementSelected(Handle, IsSelectedOptions))
							{
								DeselectHandles.Add(Handle);
							}
							else
							{
								SelectHandles.Add(Handle);
							}
						}
					}

					SelectionSet->DeselectElements(DeselectHandles, Options);
					SelectionSet->SelectElements(SelectHandles, Options);
				}
				break;
			default:
				checkf(false, TEXT("Invalid input."));
				break;
			}
		}
		else
		{
			switch (SelectionType)
			{
			case ESelectionType::Append:
			case ESelectionType::Replace:
				SelectionSet->SetSelection(EntityHandles.Left(1), Options);
				break;
			case ESelectionType::Toggle:
				{
					FTypedElementIsSelectedOptions IsSelectedOptions;
					IsSelectedOptions.SetNameForTEDSIntegration(GetTEDSSelectionSetName());
					FTypedElementHandle* SelectHandle = EntityHandles.FindByPredicate([SelectionSet, &IsSelectedOptions](const FTypedElementHandle& Handle)
						{
							return Handle && !SelectionSet->IsElementSelected(Handle, IsSelectedOptions);
						});

					if (SelectHandle)
					{
						SelectionSet->SetSelection(MakeArrayView(SelectHandle, 1), Options);
					}
					else
					{
						SelectionSet->ClearSelection(Options);
					}
				}
				break;
			default:
				checkf(false, TEXT("Invalid input."));
				break;
			}
		}
	}
}


void FEntityPrefabToolkit::ClearSelection()
{
	// We are simply going to clear the TEv1 selection set, which should handle removing the selection column from TEDS
	UTypedElementSelectionSet* SelectionSet = GetEditorModeManager().GetEditorSelectionSet();
	SelectionSet->ClearSelection(FTypedElementSelectionOptions());

	bSelectionDirty = true;
}

void FEntityPrefabToolkit::OnEntityProxyActorsToggled()
{
	ClearSelection();
}

void FEntityPrefabToolkit::SetEditingScopeRootRow(UE::Editor::DataStorage::RowHandle NewRootRow)
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !DataStorage->IsRowAvailable(PrefabEditorScopeRow))
	{
		return;
	}

	if (!DataStorage->IsRowAvailable(NewRootRow))
	{
		NewRootRow = InvalidRowHandle;
	}

	const FEditingVerseScopeStack* Existing = DataStorage->GetScopeData<FEditingVerseScopeStack>(PrefabEditorScopeRow);
	if (!ensureMsgf(Existing && !Existing->Stack.IsEmpty(),
		TEXT("No editing scope stack published on the prefab editor's own scope row; the root row cannot be updated.")))
	{
		return;
	}

	if (Existing->Stack[0].RootRow == NewRootRow)
	{
		return;
	}

	FEditingVerseScopeStack ScopeStack = *Existing;
	ScopeStack.Stack[0].RootRow = NewRootRow;
	DataStorage->SetScopeData<FEditingVerseScopeStack>(PrefabEditorScopeRow, MoveTemp(ScopeStack));

	// The verse access walk stops at RootRow, so re-filter against the new one
	bVerseAccessNeedsRefresh = true;
}

TArray<TWeakObjectPtr<verse::entity>> FEntityPrefabToolkit::QuerySelectedEntities() const
{
	using namespace UE::Editor::DataStorage;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FEntityPrefabToolkit::QuerySelectedEntities");
	TArray<TWeakObjectPtr<verse::entity>> Selection;
	if (AreEditorDataStorageFeaturesEnabled())
	{
		UE::SceneGraphEditorUtil::ForEachSelectedEntityInTEDS([&Selection](TNotNull<verse::entity*> Entity)
		{
			Selection.Add(Entity);
        	
		}, GetTEDSSelectionSetName());
	}
	else
	{
		if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			return Selection;
		}
		
		TArray<AEntityProxyActor*> SelectedEntities = EditorModeManager->GetEditorSelectionSet()->GetSelectedObjects<AEntityProxyActor>();

		for(AEntityProxyActor* ActorProxy : SelectedEntities)
		{
			Selection.Add(ActorProxy->GetEntity());
		}
	}
	
	return Selection;
}

TArray<TWeakObjectPtr<verse::component>> FEntityPrefabToolkit::QuerySelectedComponents() const
{
	using namespace UE::Editor::DataStorage;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FEntityPrefabToolkit::QuerySelectedComponents");
	TArray<TWeakObjectPtr<verse::component>> Selection;
	if (AreEditorDataStorageFeaturesEnabled())
	{
		UE::SceneGraphEditorUtil::ForEachSelectedComponentInTEDS([&Selection](TNotNull<verse::component*> Component)
		{
			Selection.Add(Component);

		}, GetTEDSSelectionSetName());
	}

	return Selection;
}

#if WITH_AUTOMATION_WORKER
TArray<TWeakObjectPtr<verse::component>> FEntityPrefabToolkit::QueryComponentsOnSelectedEntity() const
{
	using namespace UE::Editor::DataStorage;

	TArray<TWeakObjectPtr<verse::component>> Result;

	if (!SubobjectEditor)
	{
		return Result;
	}

	const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!CoreProvider)
	{
		return Result;
	}

	TFunction<void(const FSubobjectEditorTreeNodePtrType&)> WalkNode = [&](const FSubobjectEditorTreeNodePtrType& Node)
	{
		for (const FSubobjectEditorTreeNodePtrType& Child : Node->GetChildren())
		{
			WalkNode(Child);
		}

		const FSubobjectData* NodeData = Node ? Node->GetDataSource() : nullptr;
		if (!NodeData)
		{
			return;
		}

		const auto* TedsRow = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
		if (!TedsRow || !UE::SceneGraphEditorUtil::RepresentsSceneGraphComponent(*CoreProvider, *TedsRow))
		{
			return;
		}

		for (RowHandle Row : UE::SceneGraphEditorUtil::GetRepresentedItems(*CoreProvider, *TedsRow))
		{
			const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row);
			if (UObjectColumn)
			{
				if (verse::component* Comp = Cast<verse::component>(UObjectColumn->Object.Get()))
				{
					Result.Add(Comp);
				}
			}
		}
	};

	for (const FSubobjectEditorTreeNodePtrType& Root : SubobjectEditor->GetRootNodes())
	{
		WalkNode(Root);
	}

	return Result;
}
#endif // WITH_AUTOMATION_WORKER

TArray<UE::Editor::DataStorage::RowHandle> FEntityPrefabToolkit::QuerySelectedRemovedComponents() const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Rows;
	if (!HierarchyViewer || !DataStorage)
	{
		return Rows;
	}

	HierarchyViewer->ForEachSelectedRow([this, &Rows](RowHandle Row)
	{
		if (DataStorage->HasColumns<FPrefabRemovedComponentColumn>(Row))
		{
			Rows.Add(Row);
		}
	});

	return Rows;
}

TArray<UE::Editor::DataStorage::RowHandle> FEntityPrefabToolkit::QuerySelectedRemovedEntities() const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Rows;
	if (!HierarchyViewer || !DataStorage)
	{
		return Rows;
	}

	HierarchyViewer->ForEachSelectedRow([this, &Rows](RowHandle Row)
	{
		if (DataStorage->HasColumns<FPrefabRemovedEntityTag>(Row))
		{
			Rows.Add(Row);
		}
	});

	return Rows;
}

void FEntityPrefabToolkit::SelectDescendants(bool bImmediateChildrenOnly, bool bAppendSelection, bool bSelectComponents)
{
	using namespace UE::Editor::DataStorage;
	
	if (AreEditorDataStorageFeaturesEnabled() && DataStorage && HierarchyViewer)
	{
		const FHierarchyHandle Hierarchy = DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (DataStorage->IsValidHierarchyHandle(Hierarchy))
		{
			TArray<FTypedElementHandle> Handles;
			auto GetHandleForRow = [this, &Handles, bSelectComponents](const ICoreProvider& Storage, RowHandle Row)
			{
				if (UE::EntityEditor::AccessSpecifier::CanReachValueFieldFromScope(
					*DataStorage, PrefabEditorScopeRow, Row, UE::EntityEditor::AccessSpecifier::EVisibleAs::OwnClass).bAllowed)
				{
					if (Storage.IsDerivedFromTable(Row, ALevelEntity::GetEntityDataStorageTableName()) ||
						(bSelectComponents && Storage.IsDerivedFromTable(Row, "EntityComponentTable")))
					{
						if (const FTedsTypedElementColumn* HandleColumn = Storage.GetColumn<FTedsTypedElementColumn>(Row))
						{
							Handles.Add(HandleColumn->Handle);
						}
					}
				}
			};
			HierarchyViewer->ForEachSelectedRow([this, bImmediateChildrenOnly, Hierarchy, &GetHandleForRow, bAppendSelection](RowHandle Row)
			{
				if (DataStorage->IsRowAvailable(Row))
				{
					if (bImmediateChildrenOnly)
					{
						DataStorage->IterateChildren(Hierarchy, Row, [&GetHandleForRow]
							(const ICoreProvider& Storage, RowHandle Child)
						{
							GetHandleForRow(Storage, Child);
							return true;
						});
					}
					else
					{
						DataStorage->WalkDepthFirst(Hierarchy, Row, [Row, &GetHandleForRow, bAppendSelection]
							(const ICoreProvider& Storage, RowHandle, RowHandle Target)
						{
							if (Target != Row)
							{
								GetHandleForRow(Storage, Target);
							}
						});
					}
				}
			});
			if (!Handles.IsEmpty())
			{
				SelectEntities(Handles, bAppendSelection ? ESelectionType::Append : ESelectionType::Replace);
			}
		}
	}
}

TArray<UEntityPrefab*> FEntityPrefabToolkit::QuerySelectedPrefabAssets() const
{
	TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	TArray<UEntityPrefab*> SelectedPrefabAssets;

	for (const TWeakObjectPtr<verse::entity>& EntityPtr : SelectedEntities)
	{
		const verse::entity* Entity = EntityPtr.Get();
		if (!Entity)
		{
			continue;
		}

		if (UE::SceneGraphUtil::IsPrefabInstanceRoot(Entity) || UE::SceneGraphUtil::IsPrefabInstanceRootNested(Entity))
		{
			if (UEntityPrefab* Prefab = UE::SceneGraphUtil::GetPrefab(Entity, /*bSearchNested=*/ true))
			{
				SelectedPrefabAssets.AddUnique(Prefab);
			}
		}
	}

	return SelectedPrefabAssets;
}

FToolMenuContext FEntityPrefabToolkit::MakeContextMenuContext(TSharedPtr<UEntityPrefabEditorMenuContext::FViewportClickInformation> ClickInfo)
{
	const TSharedRef<FEntityPrefabToolkit> ThisToolkit = StaticCastSharedRef<FEntityPrefabToolkit>(AsShared());

	UEntityPrefabEditorMenuContext* PrefabMenuContext = NewObject<UEntityPrefabEditorMenuContext>();
	PrefabMenuContext->Toolkit = ThisToolkit;
	PrefabMenuContext->ClickInfo = MoveTemp(ClickInfo);
	PrefabMenuContext->bIsEditingEnabled = IsEditingEnabled();
	PrefabMenuContext->SelectedEntities = QuerySelectedEntities();
	PrefabMenuContext->SelectedComponents = QuerySelectedComponents();
	PrefabMenuContext->bHasRemovedEntitiesSelected = !QuerySelectedRemovedEntities().IsEmpty();
	PrefabMenuContext->bHasRemovedComponentsSelected = !QuerySelectedRemovedComponents().IsEmpty();

	FToolMenuContext MenuContext(GetToolkitCommands(), TSharedPtr<FExtender>(), PrefabMenuContext);

	// Modules that can't depend on EntityPrefabEditor read the toolkit and its open method from this
	UAssetEditorToolkitMenuContext* ToolkitMenuContext = NewObject<UAssetEditorToolkitMenuContext>();
	ToolkitMenuContext->Toolkit = ThisToolkit;
	MenuContext.AddObject(ToolkitMenuContext);
	InitToolMenuContext(MenuContext);

	return MenuContext;
}

bool FEntityPrefabToolkit::CanDeleteSelection() const
{
	if (!IsEditingEnabled())
	{
		return false;
	}

	const bool bHasComponents = !QuerySelectedComponents().IsEmpty();

	// Removed-component and removed-entity rows can't be deleted, so a mixed selection with them is ambiguous.
	if (bHasComponents && (!QuerySelectedRemovedComponents().IsEmpty() || !QuerySelectedRemovedEntities().IsEmpty()))
	{
		return false;
	}

	return (bHasComponents || !QuerySelectedEntities().IsEmpty()) && !SelectionContainsRootEntity();
}

void FEntityPrefabToolkit::DeleteSelection()
{
	using namespace EntityPrefabToolkitLocals;

	UTypedElementSelectionSet* SelectionSet = EditorModeManager->GetEditorSelectionSet();
	UTypedElementCommonActions* CommonActions = ToolkitHost.IsValid() ? ToolkitHost.Pin()->GetCommonActions() : nullptr;
	UWorld* World = GetWorld();
	if (!SelectionSet || !CommonActions || !World)
	{
		return;
	}

	TArray<FTypedElementHandle> ElementsToDelete;
	TArray<TWeakObjectPtr<verse::entity>> ReselectAnchors;
	// Children and components of deleted entities go with them; the world interfaces skip anything already destroyed, and destroyed
	// anchors drop out of the reselection because they are marked as garbage.
	GatherEntitiesToDelete(QuerySelectedEntities(), ElementsToDelete, ReselectAnchors);
	GatherComponentsToDelete(QuerySelectedComponents(), ElementsToDelete, ReselectAnchors);

	if (ElementsToDelete.IsEmpty())
	{
		return;
	}

	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	FScopedTransaction Transaction(LOCTEXT("DeleteSelection", "Delete Selection"));
	if (!CommonActions->DeleteNormalizedElements(UTypedElementRegistry::GetInstance()->CreateElementList(ElementsToDelete), World, SelectionSet, FTypedElementDeletionOptions()))
	{
		// Nothing was deleted, so keep the current selection.
		Transaction.Cancel();
		return;
	}

	TArray<FTypedElementHandle> AnchorHandles;
	for (const TWeakObjectPtr<verse::entity>& AnchorPtr : ReselectAnchors)
	{
		const verse::entity* Anchor = AnchorPtr.Get();
		const FTypedElementHandle Handle = Anchor ? UE::EntityTypedElementSupport::AcquireTypedElementHandle(Anchor, /*bAllowCreate=*/ true) : FTypedElementHandle();
		if (Handle.IsSet())
		{
			AnchorHandles.Add(Handle);
		}
	}

	SelectEntities(AnchorHandles, ESelectionType::Replace);
}

bool FEntityPrefabToolkit::CanCopySelectedEntities() const
{
	// Components don't support copy or duplicate currently
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	if (SelectedEntities.IsEmpty() || !QuerySelectedComponents().IsEmpty())
	{
		return false;
	}

	for (TWeakObjectPtr<verse::entity> EntityPtr : SelectedEntities)
	{
		verse::entity* Entity = EntityPtr.Get();
		if (!IsValid(Entity) || !UE::SceneGraphUtil::CanExportEntity(Entity) || IsRootEntity(Entity))
		{
			return false;
		}
	}

	return true;
}

void FEntityPrefabToolkit::CopySelectedEntities()
{
	auto PinnedToolkitHost = ToolkitHost.Pin();
	if (!PinnedToolkitHost)
	{
		return;
	}

	UTypedElementSelectionSet* SelectionSet = EditorModeManager->GetEditorSelectionSet();
	UTypedElementCommonActions* CommonActions = ToolkitHost.Pin()->GetCommonActions();
	if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		// Disable the function if any of these are AEntityProxyActor
		bool bHasActorProxy = false;
		SelectionSet->ForEachSelectedElementHandle([&bHasActorProxy](const FTypedElementHandle& Handle)
			{
				if (Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(Handle, /*bSilent*/ true)))
				{
					bHasActorProxy = true;
					return false;
				}
				return true;
			});
		if (bHasActorProxy)
		{
			return;
		}
	}
	else
	{
		SelectionSet->ForEachSelectedElementHandle([](const FTypedElementHandle& Handle)
			{
				if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(Handle, true)))
				{
					Proxy->PrepareEntityDuplication();
				}
			
				return true;
			});
	}
	CommonActions->CopySelectedElements(SelectionSet);
}

bool FEntityPrefabToolkit::CanCutSelectedEntities() const
{
	return CanCopySelectedEntities() && CanDeleteSelection();
}

void FEntityPrefabToolkit::CutSelectedEntities()
{
	CopySelectedEntities();
	DeleteSelection();
}

bool FEntityPrefabToolkit::CanPasteCopiedEntities()
{
	// We are simply mirroring what UEditorEngine::CanPasteSelectedActorsFromClipboard does to check if paste is valid, but we could probably use a more
	// robust system in the future once we handle copying entities directly
	FString PasteString;
	FPlatformApplicationMisc::ClipboardPaste(PasteString);
	return IsEditingEnabled() && PasteString.StartsWith( "Begin ElementGroup" );
}

void FEntityPrefabToolkit::PasteSelectedEntities()
{
	const FScopedTransaction Transaction(LOCTEXT("PasteEntities", "Paste Entities"));
	
	UTypedElementSelectionSet* SelectionSet = EditorModeManager->GetEditorSelectionSet();
	
	TArray<FTypedElementHandle> PastedHandles;
	TSharedPtr<IToolkitHost> PinnedToolkitHost = ToolkitHost.Pin();
	if (!PinnedToolkitHost)
	{
		return;
	}

	UTypedElementCommonActions* CommonActions = PinnedToolkitHost->GetCommonActions();
	FTypedElementPasteOptions Options;
	
	Options.PasteUnder = UE::EntityTypedElementSupport::AcquireTypedElementHandle(RootEntity.Get(), true);
	PastedHandles = CommonActions->PasteElements(SelectionSet, AdvancedPreviewScene->GetWorld(), Options);
	
	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
		for (const FTypedElementHandle& ElementHandle : PastedHandles)
		{
			TTypedElement<ITypedElementObjectInterface> ObjectInterface = Registry->GetElement<ITypedElementObjectInterface>(ElementHandle);
			if (ObjectInterface)
			{
				/*
				 * We need to call PostDuplicate on proxy actors so the actual underlying entity is properly duplicated after the paste
				 * Note: We cast to AEntityProxyActor but store as AActor on purpose, because we want to make sure this is only run on entities,
				 * but AEntityProxyActor::PostDuplicate is protected, so we call the Actor version
				 */
				if (AActor* PastedActor = ObjectInterface.GetObjectAs<AEntityProxyActor>())
				{
					PastedActor->PostDuplicate(EDuplicateMode::Normal);
				}
			}
		}
	}
	
	SelectionSet->SetSelection(PastedHandles, FTypedElementSelectionOptions().SetNameForTEDSIntegration(SelectionSetName));
}

void FEntityPrefabToolkit::DuplicateSelectedEntities()
{
	const FScopedTransaction Transaction(LOCTEXT("DuplicateEntities", "Duplicate Entities"));

	TArray<TWeakObjectPtr<verse::entity>> EntitiesToDuplicate = QuerySelectedEntities();
	TArray<FTypedElementHandle> DuplicatedElementHandles;

	TMap<const verse::entity*, TMap<FString, TSet<int32>>> LocalDuplicateSuffixesMap;

	for (TWeakObjectPtr<verse::entity>& EntityWeak : EntitiesToDuplicate)
	{
		if(EntityWeak.Get())
		{
			FName DuplicateNameOverride = UE::EntityNameHelpers::GetEntityNameWithoutGuid(EntityWeak.Get()->GetFName());
			DuplicateNameOverride = UE::EntityNameHelpers::MakeIncrementedEntityName(EntityWeak.Get()->GetParentNative(), DuplicateNameOverride.ToString(), &LocalDuplicateSuffixesMap);

			if (verse::entity* Entity = UE::SceneGraphUtil::DuplicateEntity(EntityWeak.Get(), DuplicateNameOverride))
			{
				DuplicatedElementHandles.Add(UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true));
			}
		}
	}

	// Select the newly duplicated entities
	GetEditorModeManager().GetEditorSelectionSet()->SetSelection(
		DuplicatedElementHandles, 
		FTypedElementSelectionOptions().SetNameForTEDSIntegration(GetTEDSSelectionSetName()));
}

bool FEntityPrefabToolkit::CanRenameSelectedEntities() const
{
	// Cannot rename the root entity as it just reverts on saving anyways.
	// We can also only rename if a single item is selected and the entity does not belong to a nested prefab.
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	return IsEditingEnabled()
		&& EntityPrefabToolkitLocals::HaveSingleElementSelection(SelectedEntities)
		&& !SelectionContainsRootEntity()
		&& UE::SceneGraphUtil::CanRenameEntity(SelectedEntities[0].Get());
}

void FEntityPrefabToolkit::RenameSelectedEntities()
{
	using namespace UE::Editor::DataStorage;
	
	// The selection is already synced to our selection so we simply execute a rename there
	if (FTableViewerRenameSelectionColumn* RenameEventColumn
		= DataStorage->GetColumn<FTableViewerRenameSelectionColumn>(HierarchyViewer->GetWidgetRowHandle()))
	{
		if (RenameEventColumn->OnRenameSelection)
		{
			RenameEventColumn->OnRenameSelection->Broadcast();
		}
	}
}

namespace EntityPrefabToolkitLocals
{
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
	VerseAccessNode = MakeShared<EntityPrefabToolkitLocals::FVerseAccessNode>(DataStorage, PrefabEditorWorldNode.ToSharedRef(), PrefabEditorScopeRow);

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

bool FEntityPrefabToolkit::IsComponentSelectionValid() const
{
	return bComponentSelectionValid;
}

void FEntityPrefabToolkit::SelectComponentInSubobjectEditor(const verse::component* Component, bool bSelectUsingCtrlDown)
{
	auto SearchEditorTree = [](auto&& Self, const FSubobjectEditorTreeNodePtrType& Node, TFunctionRef<void(FSubobjectEditorTreeNodePtrType Ptr)> Ftor) -> void
	{
		for (const FSubobjectEditorTreeNodePtrType& Child : Node->GetChildren())
		{
			Self(Self, Child, Ftor);
		}
		Ftor(Node);
	};

	auto GetComponentDataStorageRowHandles = [this](UE::Editor::DataStorage::RowHandle RowHandle, const verse::component* InComponent) -> TArray<UE::Editor::DataStorage::RowHandle>
	{
		TArray<UE::Editor::DataStorage::RowHandle> FoundRows;

		if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = DataStorage->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(RowHandle))
		{
			for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
			{
				const FTypedElementUObjectColumn* UObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row);

				if (UObjectColumn && DataStorage->HasColumns<FEntityComponentTag>(Row))
				{
					if (InComponent == Cast<verse::component>(UObjectColumn->Object.Get()))
					{
						FoundRows.Add(Row);
					}
				}
			}
		}

		return FoundRows;
	};

	const TArray<FSubobjectEditorTreeNodePtrType>& RootNodes = SubobjectEditor->GetRootNodes();

	for (const FSubobjectEditorTreeNodePtrType& Root : RootNodes)
	{
		if (const FSubobjectDataSubsystemContextData_TedsRow* const RootRow = Root->GetDataHandle().GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
		{
			// Search through the TreeNodes and look through FSubobjectDataSubsystemRowReferenceCollection for each visited node to find Component
			FSubobjectEditorTreeNodePtrType FoundTreeNode = nullptr;
			SearchEditorTree(SearchEditorTree, Root, [Component, GetComponentDataStorageRowHandles, &FoundTreeNode](FSubobjectEditorTreeNodePtrType TreeNode) -> void
			{
				const FSubobjectDataHandle DataHandle = TreeNode->GetDataHandle();
				if (const FSubobjectDataSubsystemContextData_TedsRow* const TRow = DataHandle.GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
				{
					const UE::Editor::DataStorage::RowHandle ComponentRowHandle = TRow->GetRow();
					const TArray<UE::Editor::DataStorage::RowHandle> FoundRows = GetComponentDataStorageRowHandles(ComponentRowHandle, Component);
					if (FoundRows.Num())
					{
						FoundTreeNode = TreeNode;
						return;
					}
				}
			});

			if (FoundTreeNode)
			{
				if (!SubobjectEditor->GetSelectedNodes().Contains(FoundTreeNode))
				{
					SubobjectEditor->SelectNode(FoundTreeNode, bSelectUsingCtrlDown);
				}
				return;
			}
		}
	}
}

void FEntityPrefabToolkit::SelectComponentsInSubobjectEditor(TConstArrayView<TWeakObjectPtr<verse::component>> Components)
{
	SubobjectEditor->ClearSelection();

	const TArray<FSubobjectEditorTreeNodePtrType>& RootNodes = SubobjectEditor->GetRootNodes();

	// Incompatible when the selected components belong to a different entity type than what the outliner resolved (No root node found for the selected components)
	bComponentSelectionValid = !(RootNodes.IsEmpty() && Components.Num() > 0);

	for (const TWeakObjectPtr<verse::component>& ComponentWeak : Components)
	{
		if (const verse::component* Component = ComponentWeak.Get())
		{
			SelectComponentInSubobjectEditor(Component, /*bSelectUsingCtrlDown*/ true);
		}
	}
}

void FEntityPrefabToolkit::OnHierarchyViewerSelectionChanged(UE::Editor::DataStorage::RowHandle, ESelectInfo::Type SelectInfo)
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	if (!bSelectionDirty)
	{
		// Handle selection for ghost rows (FPrefabRemovedEntityTag / FPrefabRemovedComponentColumn). These don't back a UObject and
		// shouldn't drive typed-element selection. Leave the selection iff only ghost rows are selected so right-click context menus
		// stay valid for ghost rows.
		bool bAnyLiveRow = false;
		bool bAnyGhostRow = false;
		HierarchyViewer->ForEachSelectedRow([this, &bAnyLiveRow, &bAnyGhostRow](UE::Editor::DataStorage::RowHandle Row)
		{
			// Once any live row is found, the outer "ghost-only selection" check is false
			if (bAnyLiveRow)
			{
				return;
			}

			if (DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
			{
				bAnyLiveRow = true;
			}
			else if (DataStorage->HasColumns<FPrefabRemovedEntityTag>(Row) || DataStorage->HasColumns<FPrefabRemovedComponentColumn>(Row))
			{
				bAnyGhostRow = true;
			}
		});

		if (bAnyGhostRow && !bAnyLiveRow)
		{
			return;
		}

		ClearSelection();

		HierarchyViewer->ForEachSelectedRow([this](UE::Editor::DataStorage::RowHandle Row)
		{
			if (FTypedElementUObjectColumn* Object = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
			{
				if (verse::entity* Entity = Cast<verse::entity>(Object->Object.Get()))
				{
					SelectEntity(Entity, ESelectionType::Append);
				}
				else if (verse::component* Component = Cast<verse::component>(Object->Object.Get()))
				{
					// Add components to TypedElementSelectionSet
					FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Component, /*bAllowCreate =*/ true);
					SelectEntities(Handle.IsSet() ? MakeArrayView(&Handle, 1) : TArrayView<FTypedElementHandle>(), ESelectionType::Append);
				}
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
		VerseAccessNode->RefreshVerseAccessFilter();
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

void FEntityPrefabToolkit::AddReferencedObjects(FReferenceCollector& Collector)
{
	// References to entity are replaced during verse recompile
	// Collect these references for automagic replacement
	
	for (TWeakObjectPtr<verse::entity>& SelectedObjectWeak : PreviousFrameSelection)
	{
		Collector.AddReferencedObject(SelectedObjectWeak);
	}

	Collector.AddReferencedObject(RootEntity);
}

FString FEntityPrefabToolkit::GetReferencerName() const
{
	return TEXT("FEntityPrefabToolkit");
}

TSharedRef<SWidget> FEntityPrefabToolkit::MakeAccessPreviewBanner()
{
	const TWeakPtr<FEntityPrefabToolkit> WeakToolkit = StaticCastSharedRef<FEntityPrefabToolkit>(AsShared());
	return SNew(SVerseAccessPreviewBanner)
		// Tick already reads the preview, so the banner reuses it instead of looking it up each frame
		.AccessPreview_Lambda([WeakToolkit]() -> FVerseAccessPreviewColumn
		{
			const TSharedPtr<FEntityPrefabToolkit> Toolkit = WeakToolkit.Pin();
			return Toolkit ? Toolkit->LastAccessPreview : FVerseAccessPreviewColumn();
		})
		.OnOpenSettings_Lambda([WeakToolkit]() -> void
		{
			if (const TSharedPtr<FEntityPrefabToolkit> Toolkit = WeakToolkit.Pin())
			{
				Toolkit->GetTabManager()->TryInvokeTab(PreviewAccessTabID);
			}
		});
}

void FEntityPrefabToolkit::RegisterToolsMenu()
{
	// Every prefab editor shares this menu, so the toolkit is looked up from the menu context each time it opens.
	UToolMenu* ToolsMenu = UToolMenus::Get()->ExtendMenu("AssetEditor.EntityPrefabToolkit.MainMenu.Tools");
	ToolsMenu->AddDynamicSection("PreviewAccess", FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu) -> void
	{
		const UAssetEditorToolkitMenuContext* ToolkitContext = InMenu->FindContext<UAssetEditorToolkitMenuContext>();
		if (!ToolkitContext)
		{
			return;
		}

		const TSharedPtr<FEntityPrefabToolkit> Toolkit = StaticCastSharedPtr<FEntityPrefabToolkit>(ToolkitContext->Toolkit.Pin());
		// Read-only prefabs are cooked or published, so they have nothing to preview
		if (!Toolkit || !Toolkit->DataStorage || !Toolkit->IsEditingEnabled()
			|| !UE::EntityEditor::AccessSpecifier::IsAccessPreviewAvailable(*Toolkit->DataStorage, Toolkit->PrefabEditorScopeRow))
		{
			return;
		}

		FToolMenuSection& Section =
			InMenu->AddSection("Access", LOCTEXT("AccessSection", "Access"), FToolMenuInsert(NAME_None, EToolMenuInsertType::First));
		const TWeakPtr<FEntityPrefabToolkit> WeakToolkit = Toolkit;
		Section.AddMenuEntry(
			"PreviewAccessSpecifiers",
			LOCTEXT("PreviewAccessSpecifiers", "Preview Access Specifiers"),
			LOCTEXT("PreviewAccessSpecifiers_ToolTip", "See content as it is seen from another Verse path, without changing what you are editing."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Visible"),
			FUIAction(FExecuteAction::CreateLambda([WeakToolkit]() -> void
			{
				if (const TSharedPtr<FEntityPrefabToolkit> PinnedToolkit = WeakToolkit.Pin())
				{
					PinnedToolkit->GetTabManager()->TryInvokeTab(PreviewAccessTabID);
				}
			})));
	}));
}

bool FEntityPrefabToolkit::CanDuplicateSelectedEntities() const
{
	return IsEditingEnabled() && CanCopySelectedEntities()
		&& Algo::AllOf(QuerySelectedEntities(), [](const TWeakObjectPtr<verse::entity>& EntityPtr)
		{
			const verse::entity* Entity = EntityPtr.Get();
			return IsValid(Entity) && UE::SceneGraphUtil::CanDuplicateEntity(Entity);
		});
}

void FEntityPrefabToolkit::FocusOnSelection()
{
	FocusOnSelection(EditorModeManager->GetFocusedViewportClient());
}

void FEntityPrefabToolkit::FocusOnSelection(FEditorViewportClient* TargetedClient)
{
	if (!TargetedClient)
	{
		return;
	}

	// Helper that falls back to a focus-on-point if the box is empty
	auto FocusOnBox = [this, TargetedClient](const FBoxSphereBounds& BoxSphere)
	{
		if (!TargetedClient)
		{
				return;
		}

		if (BoxSphere.BoxExtent.IsNearlyZero())
		{
			FocusOnClickedPoint(TargetedClient, BoxSphere.Origin);
			return;
		}

		TargetedClient->FocusViewportOnBox(BoxSphere.GetBox());
	};

	TArray<TWeakObjectPtr<verse::entity>> Entities = QuerySelectedEntities();

	if (Entities.IsEmpty())
	{
		// If we don't have a selection, try to focus on the whole prefab
		if (verse::entity* Entity = GetRootEntity())
		{
			FBoxSphereBounds Bounds;
			UE::SceneGraphUtil::FGetEntityBoundsOptions Options;
			Options.bIncludeOwnedEntities = true;

			if (UE::SceneGraphUtil::GetEntityBounds(Entity, Bounds, Options))
			{
				FocusOnBox(Bounds);
			}
		}
		return;
	}
	// If we got here, we have a selection

	// Use selection to try to get bounds to focus on. These might not exist if the selected entities 
	// didn't have meshes.
	FBoxSphereBounds CombinedBounds;
	bool bHaveBounds = false;
	for (TWeakObjectPtr<verse::entity>& Entity : Entities)
	{
		if (!Entity.IsValid())
		{
			continue;
		}

		FBoxSphereBounds EntityBounds;
		UE::SceneGraphUtil::FGetEntityBoundsOptions Options;
		Options.bIncludeOwnedEntities = EntityPrefabToolkitLocals::CVarFocusTargetsSubtree->GetBool();

		bool bSuccess = UE::SceneGraphUtil::GetEntityBounds(Entity.Get(), EntityBounds, Options);
		if (!bSuccess)
		{
			continue;
		}

		// If successful, merge in the bounds
		if (!bHaveBounds)
		{
			CombinedBounds = EntityBounds;
			bHaveBounds = true;
		}
		else
		{
			CombinedBounds = CombinedBounds + EntityBounds;
		}
	}

	if (bHaveBounds)
	{
		FocusOnBox(CombinedBounds);
	}
}

void FEntityPrefabToolkit::FocusOnClickedPoint(FEditorViewportClient* TargetedClient, const FVector3d& Location)
{
	if (!TargetedClient)
	{
		return;
	}

	float FocusBoxExtents = FMath::Max(0, EntityPrefabToolkitLocals::CVarFocusPointExtents->GetFloat());

	FBox FocusBox(Location - FocusBoxExtents, Location + FocusBoxExtents);
	TargetedClient->FocusViewportOnBox(FocusBox);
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

EAssetOpenMethod FEntityPrefabToolkit::GetOpenMethod() const
{
	// Force View when the package itself is cooked-for-editor, or when there's no live UEntityPrefab left at all
	// (cooking strips the source UEntityPrefab, leaving a bare UBlueprintGeneratedClass)
	if (HasEditingObject())
	{
		const UObject* EditingObject = GetEditingObject();
		const UPackage* Package = EditingObject->GetPackage();
		if ((Package && Package->bIsCookedForEditor) || !Cast<UEntityPrefab>(EditingObject))
		{
			return EAssetOpenMethod::View;
		}
	}

	return FBaseAssetToolkit::GetOpenMethod();
}

AssetEditorViewportFactoryFunction FEntityPrefabToolkit::GetViewportDelegate()
{
	return [this](const FAssetEditorViewportConstructionArgs& InArgs) -> TSharedRef<SAssetEditorViewport>
		{
			return SNew(SEntityPrefabViewport, InArgs)
				.AssetEditorToolkit(StaticCastSharedRef<FEntityPrefabToolkit>(AsShared()))
				.PreviewScene(AdvancedPreviewScene.Get());
		};
}

TSharedPtr<FEditorViewportClient> FEntityPrefabToolkit::CreateEditorViewportClient() const
{
	return nullptr;
}

TSharedPtr<FEditorViewportTabContent> FEntityPrefabToolkit::CreateEditorViewportTabContent() const
{
	return MakeShared<FEntityPrefabViewportTabContent>();
}

void FEntityPrefabToolkit::OnEditorModeManagerSelectionChanged(const UTypedElementSelectionSet* InSelectionSet)
{
	bSelectionDirty = true;
}

void FEntityPrefabToolkit::PreEditorModeManagerSelectionChanged(const UTypedElementSelectionSet* InSelectionSet)
{
	if (DetailsView)
	{
		// See comment inside the OnRemove<FTypedElementSelectionColumn> query
		DetailsView->SetObjects(TArray<UObject*>({}));
	}
}

void FEntityPrefabToolkit::PostInitAssetEditor()
{
	EditorModeManager->SetDefaultMode(FAssetEdModes::EM_AssetDefault);

	// Set up our prefab to be edited.
	// TODO: This setup might be better to do somewhere in the asset editor class instead.
	{
		UClass* PrefabGeneratedClass = GetPrefabGeneratedClass();
		checkf(PrefabGeneratedClass, TEXT("Expecting a valid entity prefab"));

		// TODO: Revisit this. Currently, the entity we place into the world is the CDO itself, which seems
		// a bit suspect, though it probably comes with some advantages.
		RootEntity = CastChecked<verse::entity>(PrefabGeneratedClass->GetDefaultObject());

		UWorld* World = AdvancedPreviewScene->GetWorld();
		checkf(World, TEXT("The preview scene and the world should be set up on toolkit construction."));
		TNotNull<ALevelEntity*> LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel);

		// The prefab editor world is purely temporary, so we don't want to save it or its transactions:
		ForEachObjectWithOuter(World, [](UObject* Object)
		{
			if (Object)
			{
				Object->SetFlags(RF_Transient);
				if (!Object->IsA<AActor>()) // Actors are expected to be transactional by the engine.
				{
					Object->ClearFlags(RF_Transactional);
				}
			}
		});
		
		LevelEntity->AddEntity(RootEntity.Get());

		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			RootProxyActor = LevelEntity->GetEntityProxyFromEntity(RootEntity.Get());
		}

		if (TabManager && TabManager->FindExistingLiveTab(FBaseAssetToolkit::ViewportTabID))
		{
			FocusOnSelection();
		}

		// The viewports were created before the root entity existed, so they only learn about it here. Panes created after
		// this point pick the columns up in ConfigureViewportWidgetRow instead.
		ForEachViewportWidgetRow([this](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle WidgetRow)
		{
			AddRootEntityColumnsToViewportWidgetRow(WidgetRow);
			return true;
		});

		// Initialize the viewport interactions for every viewport that supports it (i.e has FViewportInteractionSetupColumn)
		ForEachViewportWidgetRow([](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle WidgetRow)
		{
			const FViewportInteractionSetupColumn* InteractionColumn = Storage.GetColumn<FViewportInteractionSetupColumn>(WidgetRow);
			if (!InteractionColumn)
			{
				return true;
			}

			if (const TSharedPtr<FSimpleDelegate> OnInitializeInteraction = InteractionColumn->OnInitializeInteraction)
			{
				OnInitializeInteraction->ExecuteIfBound();
			}
			return true;
		});
	}

	// The Hierarchy Viewer was constructed in CreateWidgets() before the editing object is setup so resync its read-only state now that it's reliable
	if (DataStorage && ensure(HierarchyViewer))
	{
		HierarchyViewer->SetReadOnly(!IsEditingEnabled());
	}

	// Register the prefab editor specific common action handling
	class FPrefabEditorCommonActionsCustomization : public FTypedElementCommonActionsCustomization
	{
	public:
		FPrefabEditorCommonActionsCustomization(FEntityPrefabToolkit* InToolkit)
			: Toolkit(InToolkit)
		{
		}

		//~ See UTypedElementCommonActions for API docs
		virtual bool CanDuplicateElements(ITypedElementWorldInterface* InWorldInterface, TArrayView<const FTypedElementHandle> InElementHandles) const override
		{
			return Toolkit->CanDuplicateSelectedEntities();
		}

	private:
		FEntityPrefabToolkit* Toolkit;
	};
	TSharedPtr<IToolkitHost> PinnedToolkitHost = ToolkitHost.Pin();
	TUniquePtr<FPrefabEditorCommonActionsCustomization> PrefabEditorCustomization = MakeUnique<FPrefabEditorCommonActionsCustomization>(this);
	PinnedToolkitHost->GetCommonActions()->SetDefaultInterfaceCustomization(MoveTemp(PrefabEditorCustomization));

	// Populate the editing verse scope on the scope row
	bool bMissingProjectScope = false;
	if (DataStorage && DataStorage->IsRowAvailable(PrefabEditorScopeRow))
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Scope;

		// Publish this session's scope stack with the prefab being edited
		FEditingVerseScopeEntry PrefabEntry;
		if (const UClass* PrefabGeneratedClass = GetPrefabGeneratedClass())
		{
			PrefabEntry.VersePath = PrefabGeneratedClass->GetVersePath().ToString();
		}

		// A view only prefab is scoped to the project that opened it, so Internal and Private members are hidden like in a Verse digest.
		if (!IsEditingEnabled())
		{
			const FEditingVerseScopeStack* ProjectStack = DataStorage->GetScopeData<FEditingVerseScopeStack>(DataStorage->GetRootScope());
			// Without a project path the access checks can't hide anything and would show every Internal and Private member, so the editor is closed at the end of setup
			bMissingProjectScope = ProjectStack == nullptr || ProjectStack->Stack.IsEmpty() || ProjectStack->Stack[0].VersePath.IsEmpty();
			PrefabEntry.VersePath = bMissingProjectScope ? FString() : ProjectStack->Stack[0].VersePath;
		}
		if (const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
		{
			const RowHandle RootEntityRow = Compatibility->FindRowWithCompatibleObject(RootEntity);
			if (DataStorage->IsRowAvailable(RootEntityRow))
			{
				PrefabEntry.RootRow = RootEntityRow;
			}
		}
		FEditingVerseScopeStack ScopeStack;
		ScopeStack.Stack.Add(MoveTemp(PrefabEntry));
		DataStorage->SetScopeData<FEditingVerseScopeStack>(PrefabEditorScopeRow, MoveTemp(ScopeStack));
		DataStorage->SetScopeData<FEditorModeToolsScope>(PrefabEditorScopeRow, FEditorModeToolsScope{ .ModeTools = GetEditorModeManager().AsWeak()});

		// VerseAccessNode's first filter pass ran in CreateWidgets before any scope was published, leaving rows unfiltered; re-evaluate now that the scope exists
		if (VerseAccessNode)
		{
			VerseAccessNode->RefreshVerseAccessFilter();
		}
	}

	if(UE::Editor::DataStorage::AreEditorDataStorageFeaturesEnabled())
	{
		// The cell widget tag SetupQueries uses depends on the identifier
		HierarchyViewer->SetTableViewerIdentifier(RootEntity->GetFName());
		SetupQueries();
		SelectEntity(nullptr);
	}
	else
	{
		EditorModeManager->GetEditorSelectionSet()->OnChanged().AddSP(this, &FEntityPrefabToolkit::OnEditorModeManagerSelectionChanged);
		EditorModeManager->GetEditorSelectionSet()->OnPreChange().AddSP(this, &FEntityPrefabToolkit::PreEditorModeManagerSelectionChanged);
		OnEditorModeManagerSelectionChanged(EditorModeManager->GetEditorSelectionSet());
	}

	UE::SceneGraph::OnEntityProxyActorsToggled().AddSP(this, &FEntityPrefabToolkit::OnEntityProxyActorsToggled);

	FEntityPrefabEditorContextMenu::RegisterMenuIfNeeded();

	// A viewport that has its own commands folds them into the toolkit's list so that its shortcuts work from anywhere in
	// the editor. Viewports without a command list simply do not contribute any.
	ForEachViewportWidgetRow([this](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle WidgetRow)
	{
		if (const FViewportCommandListColumn* CommandListColumn = Storage.GetColumn<FViewportCommandListColumn>(WidgetRow))
		{
			if (const TSharedPtr<FUICommandList> ViewportCommands = CommandListColumn->CommandList)
			{
				ToolkitCommands->Append(ViewportCommands.ToSharedRef());
			}
		}
		return true;
	});

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::DeleteSelection),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanDeleteSelection));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Copy,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CopySelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanCopySelectedEntities));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Cut,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CutSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanCutSelectedEntities));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Paste,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::PasteSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanPasteCopiedEntities));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Duplicate,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::DuplicateSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanDuplicateSelectedEntities));

	ToolkitCommands->MapAction(
		FEditorViewportCommands::Get().FocusViewportToSelection,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::FocusOnSelection));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Rename,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::RenameSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanRenameSelectedEntities));

	// Start with the root entity selected so that we have things in the subobject tree viewer right away
	SelectEntity(GetRootEntity());

	// Closing is delayed until setup is done so the toolkit shuts down fully built
	if (bMissingProjectScope)
	{
		UE_LOGF(LogEntityPrefabToolkit, Error, "Root scope has no project Verse path; closing the read-only prefab view.");
		CloseWindow(EAssetEditorCloseReason::AssetUnloadingOrInvalid);
	}
}

void FEntityPrefabToolkit::CreateAddEntitySubmenu(UToolMenu* InMenu, verse::entity* OwningEntity)
{
	UE::SceneGraphEditorUIUtil::FillAddEntityMenu(InMenu, OwningEntity);
}

class FEntityDetailsPrefabSubobjectEditorUICustomization : public UE::EntityDetails::FEntityDetailsSCSEditorUICustomization
{
public:
	FEntityDetailsPrefabSubobjectEditorUICustomization();
	virtual bool HideAddComponentButton(TArrayView<UObject*> Context) const override;
	virtual bool HideBlueprintButtons(TArrayView<UObject*> Context) const override;
};

FEntityDetailsPrefabSubobjectEditorUICustomization::FEntityDetailsPrefabSubobjectEditorUICustomization() = default;

bool FEntityDetailsPrefabSubobjectEditorUICustomization::HideAddComponentButton(TArrayView<UObject*> Context) const
{
	// Unlike the level editor, the prefab editor can never show anything except entities and can have no selection
	// The FEntityDetailsSCSEditorUICustomization will return false if there is no selected entity which would cause
	// the button to be visible if the Context Objects array is either empty or does not have entity related objects
	// Force it to be hidden always here
	return true;
}

bool FEntityDetailsPrefabSubobjectEditorUICustomization::HideBlueprintButtons(TArrayView<UObject*> Context) const
{
	// Unlike the level editor, the prefab editor can never show anything except entities and can have no selection
	// The FEntityDetailsSCSEditorUICustomization will return false if there is no selected entity which would cause
	// the button to be visible if the Context Objects array is either empty or does not have entity related objects
	// Force it to be hidden always here
	return true;
}

void FEntityPrefabToolkit::CreateWidgets()
{
	// Push the prefab editor context so child widgets (e.g. SSubobjectBlueprintEditor)
	// see it as their parent via GetCurrentScope() during construction.
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	FBaseAssetToolkit::CreateWidgets();

	if (TSharedPtr<FEntityPrefabViewportTabContent> PrefabViewportTabContent = StaticCastSharedPtr<FEntityPrefabViewportTabContent>(ViewportTabContent))
	{
		PrefabViewportTabContent->SetConfigureWidgetRowDelegate(
			FConfigurePrefabViewportWidgetRow::CreateSP(this, &FEntityPrefabToolkit::ConfigureViewportWidgetRow));
	}

	DetailsView->SetIsPropertyEditingEnabledDelegate(FIsPropertyEditingEnabled::CreateSP(this, &FEntityPrefabToolkit::IsEditingEnabled));

	// The right column holds the override widget
	DetailsView->SetRightColumnMinWidth(44);

	SAssignNew(SubobjectEditor, SSubobjectBlueprintEditor)
		.ObjectContext(this, &FEntityPrefabToolkit::GetSubobjectEditorContextObject)
		.OnSelectionUpdated(this, &FEntityPrefabToolkit::OnSubobjectEditorSelectionChanged)
		.AllowEditing(this, &FEntityPrefabToolkit::IsEditingEnabled);

	SubobjectEditor->SetSelectionSet(EditorModeManager->GetEditorSelectionSet());
	SubobjectEditor->SetUICustomization(MakeShared<FEntityDetailsPrefabSubobjectEditorUICustomization>());
	DetailsView->SetObjectFilter(MakeShared<FEntityDetailsViewObjectFilter>(FEntityDetailsViewObjectFilter::EComponentRedirection::OwnerActor));

	TSharedPtr<FEntityDetailsViewObjectFilter> ObjectFilter = MakeShared<FEntityDetailsViewObjectFilter>(
		FEntityDetailsViewObjectFilter::EComponentRedirection::OwnerActor);
	DetailsView->SetObjectFilter(ObjectFilter);

	// We would like to update the gizmo position as transforms are edited in the detail panel. The solution here
	//  is not perfect because it doesn't update as transform entries are scrubbed, only once the scrubbing ends.
	//  However this seems nicer/simpler than other approaches, which would likely be either to listen to PostEditChange
	//  events on selected objects (which would require changing what we're listening to as selection changes) or
	//  querying TEDS for selection every time we get the pivot via FEntityPrefabEditorViewportClient::GetWidgetLocation().
	//  For reference, blueprint editor holds cached selection and uses it in FSCSEditorViewportClient::GetWidgetLocation,
	//  and level editor gets an update from GUnrealEd->UpdatePivotLocationForSelection() being called in detail customization.
	DetailsView->OnFinishedChangingProperties().AddSPLambda(this, [this](const FPropertyChangedEvent&) 
	{ 
		UpdateGizmoPivotLocation(QuerySelectedEntities(), QuerySelectedComponents());
	});

	// For now, the display manager gets created in the filter and has to be retrieved from there
	TSharedPtr<FEntityDetailsDisplayManager> DisplayManager = StaticCastSharedPtr<FEntityDetailsDisplayManager>(ObjectFilter->GetDisplayManager());
	DisplayManager->OnComponentListModified.AddSPLambda(this, [this](FEntityDetailsDisplayManager*) 
	{
		ForEachViewportWidgetRow([](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle WidgetRow)
			{
				const FViewportInvalidationColumn* InvalidationColumn = Storage.GetColumn<FViewportInvalidationColumn>(WidgetRow);
				if (InvalidationColumn && InvalidationColumn->OnInvalidate)
				{
					InvalidationColumn->OnInvalidate->Broadcast();
				}
				return true;
			});
	});

	if (EntityPrefabToolkitLocals::CVarDisconnectLevelEditorHooksInPrefabEditor->GetBool() == false)
	{
		FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
		LevelEditor.OnComponentsEdited().AddRaw(this, &FEntityPrefabToolkit::OnComponentsEdited);
	}
	
	if (DataStorage)
	{
		CreateHierarchyViewer();
	}
}

void FEntityPrefabToolkit::CreateEditorModeManager()
{
	EditorModeManager = MakeShared<EntityPrefabToolkitLocals::FTedsEditorModeManager>(GetTEDSSelectionSetName());

	// Set our advanced preview scene in the EditorModeManager
	StaticCastSharedPtr<FAssetEditorModeManager>(EditorModeManager)->SetPreviewScene(AdvancedPreviewScene.Get());

	// Hook up the ITF gizmos and viewport interactions
	EditorModeManager->SetSupportsViewportITF(true);
	if (UModeManagerInteractiveToolsContext* ToolsContext = EditorModeManager->GetInteractiveToolsContext())
	{
		ToolsContext->SetViewportInteractionsEnabled(true);
	}
}

void FEntityPrefabToolkit::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	FBaseAssetToolkit::RegisterTabSpawners(InTabManager);

	// Both the Subobject Editor/DetailsPanel and the Outliner build their own view-mode logic to allow
	// selection and panel navigation that the default View mode would otherwise restrict
	if (const TSharedPtr<FTabSpawnerEntry> DetailsSpawner = InTabManager->FindTabSpawnerFor(DetailsTabID))
	{
		DetailsSpawner->SetReadOnlyBehavior(ETabReadOnlyBehavior::Custom);
	}

	// Custom keeps the viewport navigable and selectable in View Only mode, the viewport client disables the gizmo/drag-drop edit paths
	if (const TSharedPtr<FTabSpawnerEntry> ViewportSpawner = InTabManager->FindTabSpawnerFor(FBaseAssetToolkit::ViewportTabID))
	{
		ViewportSpawner->SetReadOnlyBehavior(ETabReadOnlyBehavior::Custom);
	}

	InTabManager->RegisterTabSpawner(OutlinerTabID, FOnSpawnTab::CreateSP(this, &FEntityPrefabToolkit::SpawnTab_Outliner))
		.SetDisplayName(LOCTEXT("Outliner", "Outliner"))
		.SetGroup(AssetEditorTabsCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Outliner"))
		.SetReadOnlyBehavior(ETabReadOnlyBehavior::Custom);

	InTabManager->RegisterTabSpawner(PreviewSettingsTabID, FOnSpawnTab::CreateSP(this, &FEntityPrefabToolkit::SpawnTab_PreviewSceneSettings))
		.SetDisplayName(LOCTEXT("PreviewSceneTab", "Preview Scene Settings"))
		.SetGroup(AssetEditorTabsCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"))
		.SetReadOnlyBehavior(ETabReadOnlyBehavior::Disabled);

	InTabManager->RegisterTabSpawner(ClassSettingsTabID, FOnSpawnTab::CreateSP(this, &FEntityPrefabToolkit::SpawnTab_ClassSettings))
		.SetDisplayName(LOCTEXT("ClassSettingsTab", "Class Settings"))
		.SetGroup(AssetEditorTabsCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Toolbar.Settings"))
		.SetReadOnlyBehavior(ETabReadOnlyBehavior::Disabled);

	// Opened from the Tools menu or the viewport banner. Read-only prefabs and cooked content has nothing to preview access for.
	InTabManager->RegisterTabSpawner(PreviewAccessTabID, FOnSpawnTab::CreateSP(this, &FEntityPrefabToolkit::SpawnTab_PreviewAccess))
		.SetDisplayName(LOCTEXT("PreviewAccessTab", "Preview Access"))
		.SetGroup(AssetEditorTabsCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Visible"))
		.SetReadOnlyBehavior(ETabReadOnlyBehavior::Hidden)
		.SetMenuType(ETabSpawnerMenuType::Hidden);
}

void FEntityPrefabToolkit::OnClose()
{
	// Remove the CDO RootEntity from the world to reset it.
	if (TStrongObjectPtr<verse::entity> Entity = RootEntity.Pin())
	{
		verse::entity* Parent = Entity->GetParentNative();
		checkf(Parent != nullptr, TEXT("Expected Entity to still be in the World."));

		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			TNotNull<ALevelEntity*> LevelEntityActor = ALevelEntity::GetLevelEntityActorChecked(Entity.Get());
			AEntityProxyActor* Proxy = LevelEntityActor->GetEntityProxyFromEntity(Entity.Get());
			checkf(Proxy != nullptr, TEXT("Expected proxy to exist."));

			LevelEntityActor->DestroyEntity(Entity.Get(), Proxy);
		}
		else
		{
			ensureMsgf(UE::SceneGraphAPI::RemoveOwnedEntity(Parent, Entity.Get()), TEXT("Expected Entity to be removed from World."));
		}

		RootEntity.Reset();
		RootProxyActor.Reset();
	}
	
	if (UEntityPrefabEditorSettings* Settings = GetMutableDefault<UEntityPrefabEditorSettings>())
	{
		Settings->SaveConfig();
	}

	// The dtor will release the world which cleans up the rest.
}

void FEntityPrefabToolkit::OnBuildViewportInteractions(UViewportInteractionsBehaviorSource* Source)
{
	FAssetEditorToolkit::OnBuildViewportInteractions(Source);
	UE::Editor::ViewportInteractions::AddDefaultDragToolsInteractions(Source);
}

void FEntityPrefabToolkit::AddViewportOverlayWidget(TSharedRef<SWidget> InViewportOverlayWidget, int32 ZOrder)
{
	using namespace UE::Editor::DataStorage;

	const RowHandle WidgetRow = FindOverlayTargetViewportRow();
	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (const FViewportOverlayColumn* OverlayColumn = DataStorage->GetColumn<FViewportOverlayColumn>(WidgetRow))
	{
		if (const TSharedPtr<FViewportAddOverlay> AddOverlay = OverlayColumn->AddOverlay)
		{
			AddOverlay->ExecuteIfBound(InViewportOverlayWidget, ZOrder);
		}
	}
}

void FEntityPrefabToolkit::RemoveViewportOverlayWidget(TSharedRef<SWidget> InViewportOverlayWidget)
{
	using namespace UE::Editor::DataStorage;

	const RowHandle WidgetRow = FindOverlayTargetViewportRow();
	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (const FViewportOverlayColumn* OverlayColumn = DataStorage->GetColumn<FViewportOverlayColumn>(WidgetRow))
	{
		if (const TSharedPtr<FViewportRemoveOverlay> RemoveOverlay = OverlayColumn->RemoveOverlay)
		{
			RemoveOverlay->ExecuteIfBound(InViewportOverlayWidget);
		}
	}
}

void FEntityPrefabToolkit::FindInContentBrowser_Execute()
{
	const TArray<UEntityPrefab*> SelectedPrefabs = QuerySelectedPrefabAssets();
	
	// No prefab selected. Fall back to the base toolkit behavior (browse to the asset being edited)
	if (SelectedPrefabs.IsEmpty())
	{
		FBaseAssetToolkit::FindInContentBrowser_Execute();
		return;
	}

	TArray<UObject*> AssetsToSync(SelectedPrefabs);
	GEditor->SyncBrowserToObjects(AssetsToSync);
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_Viewport(const FSpawnTabArgs& Args)
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard Guard(PrefabEditorScopeRow);
	
	TSharedRef< SDockTab > DockableTab =
		SNew(SDockTab);

	const FString LayoutId = FString("EntityPrefabViewport");
	ViewportTabContent->Initialize(ViewportDelegate, DockableTab, LayoutId);

	// Ensure viewport layout configuration will persist
	DockableTab->SetOnPersistVisualState(
		SDockTab::FOnPersistVisualState::CreateSP(
			ViewportTabContent.ToSharedRef(), &FEditorViewportTabContent::SaveConfig));

	return DockableTab;
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_Details(const FSpawnTabArgs& Args)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Scope;

	if (DataStorage)
	{
		// Remove any row from a previously spawned Details tab before replacing it
		if (DataStorage->IsRowAvailable(DetailsPanelScopeRow))
		{
			DataStorage->RemoveScopeRow(DetailsPanelScopeRow);
		}
		DetailsPanelScopeRow = DataStorage->AddScopeRow(TEXT("Prefab Editor Details Panel"));
		DataStorage->SetParentScope(DetailsPanelScopeRow, PrefabEditorScopeRow);
	}
	FPushScopeGuard PushScopeGuard(DetailsPanelScopeRow);

	TSharedPtr<SDockTab> DetailsTab = SNew(SDockTab)
		.Label(LOCTEXT("BaseDetailsTitle", "Details"))
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SSplitter)
					.MinimumSlotHeight(80.0f)
					.Orientation(Orient_Vertical)
					.Style(FAppStyle::Get(), "SplitterDark")
					.PhysicalSplitterHandleSize(2.0f)
				+ SSplitter::Slot()
				.SizeRule(SSplitter::ESizeRule::FractionOfParent)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SNew(SBox)
						.Padding(FMargin(2.0f, 0.0f, 2.0f, 0.0f))
						.Content()
						[
							SubobjectEditor->AsShared()
						]
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.Padding(2.0f, 48.0f, 2.0f, 2.0f)
					[
						SNew(STextBlock)
							.Text(LOCTEXT("IncompatibleComponentsMessage", "Selected components/entities are not of the same type."))
							.AutoWrapText(true)
							.Justification(ETextJustify::Center)
							.Visibility_Lambda([this]() { return this->IsComponentSelectionValid() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.Padding(2.0f, 48.0f, 2.0f, 2.0f)
					[
						SNew(STextBlock)
							.Text(LOCTEXT("NoSelectionMessage", "Select an entity or component in the Prefab Outliner to view its details."))
							.AutoWrapText(true)
							.Justification(ETextJustify::Center)
							.Visibility_Lambda([this]()
							{
								// When the selection is invalid, hide this warning in favor of the Incompatibility message above 
								return IsComponentSelectionValid() && SubobjectEditor->GetRootNodes().IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
							})
					]
				]
				+ SSplitter::Slot()
				.SizeRule(SSplitter::ESizeRule::FractionOfParent)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						DetailsView.ToSharedRef()
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.Padding(2.0f, 24.0f, 2.0f, 2.0f)
					[
						SNew(STextBlock)
							.Text(LOCTEXT("NoComponentSelectedMessage", "Select the root entity or a component to view its details."))
							.AutoWrapText(true)
							.Justification(ETextJustify::Center)
							.Visibility_Lambda([this]()
							{
								// Show only when an entity is selected in the outliner (root nodes populated) but no component
								// has been selected yet
								if (IsComponentSelectionValid() && !SubobjectEditor->GetRootNodes().IsEmpty() && DetailsView->GetSelectedObjects().IsEmpty())
								{
									return EVisibility::HitTestInvisible;
								}
								return EVisibility::Collapsed;
							})
					]
				]
			]
		];

	// Closing just the Details tab removes its scope row; closing the whole editor cleans scope through the destructor instead.
	DetailsTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSPLambda(
		this,
		[this](TSharedRef<SDockTab>)
		{
			if (DataStorage && DataStorage->IsRowAvailable(DetailsPanelScopeRow))
			{
				DataStorage->RemoveScopeRow(DetailsPanelScopeRow);
				DetailsPanelScopeRow = UE::Editor::DataStorage::InvalidRowHandle;
			}
		}));

	return DetailsTab.ToSharedRef();
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_Outliner(const FSpawnTabArgs& Args)
{
	TSharedRef<SDockTab> SpawnedTab = SNew(SDockTab)
		.Label(LOCTEXT("OutlinerTitle", "Outliner"))
		[
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
			SNew(SInvalidationPanel)
			.UseDynamicInvalidation(true)
			[
#endif
				HierarchyViewer ? HierarchyViewer->AsShared() : SNullWidget::NullWidget
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
			]
#endif
		];

	return SpawnedTab;
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_PreviewSceneSettings(const FSpawnTabArgs& Args)
{
	check(Args.GetTabId() == PreviewSettingsTabID);

	TSharedRef<SWidget> InWidget = SNullWidget::NullWidget;
	if (AdvancedPreviewScene.IsValid())
	{
		FAdvancedPreviewSceneModule& AdvancedPreviewSceneModule = FModuleManager::LoadModuleChecked<FAdvancedPreviewSceneModule>("AdvancedPreviewScene");
		InWidget = AdvancedPreviewSceneModule.CreateAdvancedPreviewSceneSettingsWidget(AdvancedPreviewScene.ToSharedRef());
	}

	TSharedRef<SDockTab> SpawnedTab = SNew(SDockTab)
		.Label(LOCTEXT("EntityPrefabPreviewScene_TabTitle", "Preview Scene Settings"))
		[
			SNew(SBox)
				[
					InWidget
				]
		];

	return SpawnedTab;
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_ClassSettings(const FSpawnTabArgs& Args)
{
	check(Args.GetTabId() == ClassSettingsTabID);

	// Since we're not using a real DetailsCustomization here, add some useful padding/bg colors to add table like row/column outlines
	const FMargin LabelGridLinePadding(0.f, 0.f, 1.f, 1.f);
	const FMargin ValueGridLinePadding(0.f, 0.f, 0.f, 1.f);
	const FMargin LabelContentPadding(20.f, 4.f, 10.f, 4.f);
	const FMargin ValueContentPadding(12.f, 2.f, 4.f, 2.f);

	// Resolve the verse row for the opened prefab once. The widgets below cache this
	// row for their lifetime; the row is not expected to change while the tab is open.
	const UE::Editor::DataStorage::RowHandle VerseRow = GetVerseRowForOpenedPrefab();
	const bool bHasVerseRow = (DataStorage != nullptr && DataStorage->IsRowAvailable(VerseRow));
	const bool bHasConstructAccess = (bHasVerseRow && RowHasConstructorAccess(VerseRow));

	// Read and Construct Access rows share one condition: both are meaningless without a prefab class.
	// GetEditingObject() doesn't change for the lifetime of this tab, so this doesn't need to be live.
	const EVisibility AccessRowVisibility = (GetPrefabGeneratedClass() != nullptr) ? EVisibility::Visible : EVisibility::Collapsed;

	// Scope-list rows only appear when (a) the row supports the verb and (b) the current
	// access value for that verb is Scoped. When the row isn't supported the conditions
	// can't change at runtime, so we return a static Collapsed attribute and skip the
	// per-tick lambda entirely. Otherwise the lambda re-reads the column on each tick;
	// column reads are hash lookups so this is cheap.
	UE::Editor::DataStorage::ICoreProvider* Storage = DataStorage;
	auto MakeScopedVisibility = [Storage, VerseRow](EVerseAccessSpecifierComboVerb Verb, bool bRowSupported) -> TAttribute<EVisibility>
		{
			if (!bRowSupported)
			{
				return TAttribute<EVisibility>(EVisibility::Collapsed);
			}
			return TAttribute<EVisibility>::Create(TAttribute<EVisibility>::FGetter::CreateLambda(
				[Storage, VerseRow, Verb]()
					{
						return SVerseAccessSpecifierCombo::ReadAccessValue(Storage, VerseRow, Verb) == TOptional<EVerseAccessLevel>(EVerseAccessLevel::Scoped)
							? EVisibility::Visible
							: EVisibility::Collapsed;
					}));
		};
	const TAttribute<EVisibility> ReadScopesRowVisibility = MakeScopedVisibility(EVerseAccessSpecifierComboVerb::Read, bHasVerseRow);
	const TAttribute<EVisibility> ConstructScopesRowVisibility = MakeScopedVisibility(EVerseAccessSpecifierComboVerb::Construct,
		bHasConstructAccess);

	// Each widget below opens its own FScopedTransaction around the TEDS write and calls
	// Prefab->Modify() inside that scope, so dirtying and undo registration happen at the
	// write site. The widgets receive a WeakObjectPtr<UEntityPrefab> argument so they can
	// reach the prefab without a callback hop through the toolkit.
	const TWeakObjectPtr<UEntityPrefab> WeakPrefab = Cast<UEntityPrefab>(GetEditingObject());

	// Mirrors SVerseAccessSpecifierCombo::IsEditable.
	const bool bCanEditAccess = bHasVerseRow && WeakPrefab.IsValid();

	return SNew(SDockTab)
		.Label(LOCTEXT("PrefabEditor_ClassSettingsTitle", "Class Settings"))
		[
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
			SNew(SInvalidationPanel)
			.UseDynamicInvalidation(true)
			[
#endif
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				[
					// Scoped grant lists can grow past the tab's height
					SNew(SScrollBox)

					// Generic Settings Header at the top of Dock Tab
					+ SScrollBox::Slot()
					.AutoSize()
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
						.Padding(FMargin(6.f, 4.f, 6.f, 4.f))
						[
							SNew(STextBlock)
							.Text(LOCTEXT("PrefabEditor_SettingsCategory", "Settings"))
							.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
						]
					]

					// Table of Class Settings properties styled similarly to a standard IDetailsViewCustomization panel
					+ SScrollBox::Slot()
					.AutoSize()
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
						.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Recessed"))
						.Padding(FMargin(0.f, 1.f, 0.f, 0.f))
						[
							SNew(SGridPanel)
							.FillColumn(1, 1.f)

							+ SGridPanel::Slot(0, 0)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PrefabEditor_NameLabel", "Name"))
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
									]
								]
							]

							+ SGridPanel::Slot(1, 0)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SEditableTextBox)
										.Text(this, &FEntityPrefabToolkit::GetPrefabName)
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
										.IsEnabled(false)
									]
								]
							]

							+ SGridPanel::Slot(0, 1)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PrefabEditor_SuperclassLabel", "Superclass"))
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
									]
								]
							]

							+ SGridPanel::Slot(1, 1)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SHorizontalBox)

										+ SHorizontalBox::Slot()
										.AutoWidth()
										[
											SNew(SEditableTextBox)
											.Text(this, &FEntityPrefabToolkit::GetPrefabSuperclassName)
											.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
											.IsReadOnly(true)
											.IsEnabled(false)
										]

										+ SHorizontalBox::Slot()
										.AutoWidth()
										.VAlign(VAlign_Center)
										.Padding(FMargin(12.f, 0.f, 0.f, 0.f))
										[
											SNew(SHyperlink)
											.Text(LOCTEXT("PrefabEditor_OpenSuperclassPrefabLabel", "Open Prefab"))
											.ToolTipText(LOCTEXT("PrefabEditor_OpenSuperclassPrefab_ToolTip", "Click to open the superclass prefab asset in the Prefab Editor."))
											.Style(FAppStyle::Get(), "Common.GotoBlueprintHyperlink")
											.OnNavigate(this, &FEntityPrefabToolkit::OpenSuperclassInPrefabEditor)
											.Visibility_Lambda([this]()
											{
												// Link is hidden when there's no superclass, or the superclass is a native (non-Blueprint) type with no asset to open
												return CanOpenSuperclassInPrefabEditor() ? EVisibility::Visible : EVisibility::Hidden;
											})
										]
									]
								]
							]

							// Row 2: Access (label)
							+ SGridPanel::Slot(0, 2)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								.Visibility(AccessRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PrefabEditor_ReadAccessLabel", "Access"))
										.ToolTipText(LOCTEXT("PrefabEditor_ReadAccess_ToolTip", "Controls who can see and use this class. PUBLIC: Anyone can access it, including code and content outside this module. INTERNAL: Only code and content in the same module can access it. SCOPED: Works like Internal and also grants access to the Verse paths listed."))
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
									]
								]
							]

							// Row 2: Access (value)
							+ SGridPanel::Slot(1, 2)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								.Visibility(AccessRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SVerseAccessSpecifierCombo)
										.Storage(DataStorage)
										.VerseRow(VerseRow)
										.Verb(EVerseAccessSpecifierComboVerb::Read)
										.Prefab(WeakPrefab)
									]
								]
							]

							// Row 3: Read scope grants (label)
							+ SGridPanel::Slot(0, 3)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								.Visibility(ReadScopesRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
								]
							]

							// Row 3: Read scope grants (value)
							+ SGridPanel::Slot(1, 3)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								.Visibility(ReadScopesRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SVerseScopeGrantsList)
										.IsEnabled(bCanEditAccess)
										.Storage(DataStorage)
										.VerseRow(VerseRow)
										.Verb(EVerseAccessSpecifierComboVerb::Read)
										.Prefab(WeakPrefab)
									]
								]
							]

							// Row 4: Construct Access (label)
							+ SGridPanel::Slot(0, 4)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								.Visibility(AccessRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PrefabEditor_ConstructAccessLabel", "Construct Access"))
										.ToolTipText(LOCTEXT("PrefabEditor_ConstructAccess_ToolTip", "Controls who can create new instances of this class, such as placing it in a level or adding it as a component. Restricted by Access, where code that can't access the class can't construct it, even if Construct Access is broader."))
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
									]
								]
							]

							// Row 4: Construct Access (value)
							+ SGridPanel::Slot(1, 4)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								.Visibility(AccessRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SVerseAccessSpecifierCombo)
										.Storage(DataStorage)
										.VerseRow(VerseRow)
										.Verb(EVerseAccessSpecifierComboVerb::Construct)
										.Prefab(WeakPrefab)
									]
								]
							]

							// Row 5: Construct scope grants (label)
							+ SGridPanel::Slot(0, 5)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								.Visibility(ConstructScopesRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
								]
							]

							// Row 5: Construct scope grants (value)
							+ SGridPanel::Slot(1, 5)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								.Visibility(ConstructScopesRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SVerseScopeGrantsList)
										.IsEnabled(bCanEditAccess)
										.Storage(DataStorage)
										.VerseRow(VerseRow)
										.Verb(EVerseAccessSpecifierComboVerb::Construct)
										.Prefab(WeakPrefab)
									]
								]
							]
						]
					]
				]
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
			]
#endif
		];
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_PreviewAccess(const FSpawnTabArgs& Args)
{
	check(Args.GetTabId() == PreviewAccessTabID);

	return SNew(SDockTab)
		.Label(LOCTEXT("PrefabEditor_PreviewAccessTitle", "Preview Access"))
		[
			DataStorage
				? StaticCastSharedRef<SWidget>(SNew(SVerseAccessPreviewSettings)
					.Storage(DataStorage)
					.ScopeRow(PrefabEditorScopeRow))
				: SNullWidget::NullWidget
		];
}

FText FEntityPrefabToolkit::GetPrefabName() const
{
	const UObject* EditingObj = GetEditingObject();
	return EditingObj ? FText::FromString(EditingObj->GetName()) : FText::GetEmpty();
}

FText FEntityPrefabToolkit::GetPrefabSuperclassName() const
{
	if (const UClass* GeneratedClass = GetPrefabGeneratedClass())
	{
		if (UClass* SuperClass = GeneratedClass->GetSuperClass())
		{
			return UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(SuperClass);
		}
	}
	return FText::GetEmpty();
}

void FEntityPrefabToolkit::OpenSuperclassInPrefabEditor() const
{
	if (const UClass* GeneratedClass = GetPrefabGeneratedClass())
	{
		UE::SceneGraphEditorUtil::OpenPrefabClassEditor(GeneratedClass->GetSuperClass());
	}
}

bool FEntityPrefabToolkit::CanOpenSuperclassInPrefabEditor() const
{
	if (const UClass* GeneratedClass = GetPrefabGeneratedClass())
	{
		return UE::SceneGraphEditorUtil::CanOpenPrefabClassEditor(GeneratedClass->GetSuperClass());
	}
	return false;
}

UE::Editor::DataStorage::RowHandle FEntityPrefabToolkit::GetVerseRowForOpenedPrefab() const
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage == nullptr)
	{
		return InvalidRowHandle;
	}

	RowHandle Row = InvalidRowHandle;
	const UEntityPrefab* Prefab = Cast<UEntityPrefab>(GetEditingObject());
	if (Prefab != nullptr && IsEditingEnabled())
	{
		// If the project loaded with a failed Verse compile and a prefab that was never cooked it possible there is no row for it.
		// To ensure access specifiers are still editable, create the row if it is missing.  The incorrect access specifier could be the reason for the failure in the first place.
		// Normal happy path will find the existing one.
		Row = UE::EntityPrefabEditor::FindOrCreateVersePathRow(*DataStorage, *Prefab);
	}
	else if (const UClass* GeneratedClass = GetPrefabGeneratedClass())
	{
		// View-only prefabs (cooked, or in a cooked-for-editor package) can't have their access edited, and their rows come from cooked
		// data, so only look the row up.
		Row = ResolveClassVersePathRow(*DataStorage, *GeneratedClass).GetValueOr(FTedsRowHandle{});
	}

	const EVersePathKind Kind = GetVersePathKind(*DataStorage, Row).GetValueOr(EVersePathKind::Undetermined);
	if (Kind != EVersePathKind::Class && Kind != EVersePathKind::Interface)
	{
		return InvalidRowHandle;
	}

	return Row;
}

bool FEntityPrefabToolkit::RowHasConstructorAccess(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage == nullptr)
	{
		return false;
	}
	return GetVersePathAccess(*DataStorage, Row, EVersePathAccessSetting::Construct).HasValue();
}

void FEntityPrefabToolkit::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FEntityPrefabToolkit::Tick");

	using namespace UE::Editor::DataStorage;

	// Push the prefab editor context so child operations see it
	Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	// Enforcement is scope data, not data on the filtered rows, so the Verse access filter doesn't notice when it changes
	if (DataStorage)
	{
		const Scope::FScopeDataVersion AccessEnforcementVersion = DataStorage->GetScopeDataVersion<FVerseAccessSpecifierEnforcementColumn>(PrefabEditorScopeRow);
		if (AccessEnforcementVersion != LastAccessEnforcementVersion)
		{
			LastAccessEnforcementVersion = AccessEnforcementVersion;
			// The version moves on any scope data write to the row that holds the column, so only refresh when the value flips
			const bool bAccessEnforced = UE::EntityEditor::AccessSpecifier::AreAccessSpecifiersEnforced(*DataStorage, PrefabEditorScopeRow);
			if (!LastAccessEnforced.IsSet() || LastAccessEnforced.GetValue() != bAccessEnforced)
			{
				LastAccessEnforced = bAccessEnforced;
				bVerseAccessNeedsRefresh = true;
			}
		}
	}

	bool bAnyComponentSelected = false;
	bool bSelectionChanged = false;

	// The access preview changes what is listed, marked and shown in details
	if (DataStorage)
	{
		using namespace UE::EntityEditor::AccessSpecifier;

		const TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> PublishedAccessPreview =
			GetAccessPreview(*DataStorage, PrefabEditorScopeRow);
		const FVerseAccessPreviewColumn AccessPreview = PublishedAccessPreview.HasValue()
			? PublishedAccessPreview.GetValue()
			: FVerseAccessPreviewColumn();

		if (AccessPreview != LastAccessPreview)
		{
			LastAccessPreview = AccessPreview;
			bVerseAccessNeedsRefresh = true;
		}
	}

	// Before the selection is handled, since it can change the selection
	if (bVerseAccessNeedsRefresh)
	{
		bVerseAccessNeedsRefresh = false;
		RefreshVerseAccessViews();
	}
	// Preview hides what the previewed path can't see, so a new selection of it moves to the root
	else if (bSelectionDirty && IsSelectionHiddenByAccessPreview())
	{
		SelectEntity(GetRootEntity());
	}

	if (bSelectionDirty)
	{
		if (HierarchyViewer)
		{
			HierarchyViewer->ClearSelection();
		}

		TArray<TWeakObjectPtr<verse::entity>> NewSelection = QuerySelectedEntities();

		int32 NewSize = Algo::RemoveIf(NewSelection, [](TWeakObjectPtr<verse::entity> WeakPtr)
		{
			return WeakPtr.Get() == nullptr;
		});
		NewSelection.SetNum(NewSize);

		TArray<TWeakObjectPtr<verse::component>> NewComponentSelection = QuerySelectedComponents();
		int32 NewComponentArraySize = Algo::RemoveIf(NewComponentSelection, [](TWeakObjectPtr<verse::component> WeakPtr)
		{
			return WeakPtr.Get() == nullptr;
		});
		NewComponentSelection.SetNum(NewComponentArraySize);
		bAnyComponentSelected = (NewComponentSelection.Num() > 0);

		const ICompatibilityProvider* Compat = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);

		if (Compat && DataStorage && HierarchyViewer)
		{
			for (const TWeakObjectPtr<verse::entity>& Entity : NewSelection)
			{
				RowHandle Row = Compat->FindRowWithCompatibleObject(Entity.Get());

				if (DataStorage->IsRowAvailable(Row))
				{
					HierarchyViewer->SetSelection(Row, true, ESelectInfo::Direct);
					HierarchyViewer->ScrollIntoView(Row);
				}
			}

			for (const TWeakObjectPtr<verse::component>& Component : NewComponentSelection)
			{
				const RowHandle Row = Compat->FindRowWithCompatibleObject(Component.Get());
				if (DataStorage->IsRowAvailable(Row))
				{
					HierarchyViewer->SetSelection(Row, true, ESelectInfo::Direct);
				}
			}
		}

		auto ComponentIsSelected = [this](TNotNull<const verse::component*> Component)
		{
			if (!IsComponentSelectionValid())
			{
				return false;
			}

			const ICompatibilityProvider* const Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			if (!Compatibility || !DataStorage)
			{
				return false;
			}
			const RowHandle Row = Compatibility->FindRowWithCompatibleObjectExplicit(Component);
			return DataStorage->HasColumns<FTypedElementSelectionColumn>(Row);
		};

		for (TWeakObjectPtr<verse::entity> SelectedEntityWeak : PreviousFrameSelection)
		{
			verse::entity* Entity = SelectedEntityWeak.Get();
			// Note that in cases such as undoing the duplication of an entity, PreviousFrameSelection 
			//  may hold an entity that no longer exists, hence these checks 
			if (IsValid(Entity) && Entity->GetWorld())
			{
				UE::SceneGraphUtil::UpdateSelectionRenderData(Entity);
			}
		}

		for (const TWeakObjectPtr<verse::component> SelectedComponentWeak : PreviousFrameComponentSelection)
		{
			if (verse::component* const Component = SelectedComponentWeak.Get())
			{
				Component->SetRenderAsSelected(ComponentIsSelected(Component));		
			}
		}

		for (TWeakObjectPtr<verse::entity> SelectedEntityWeak : NewSelection)
		{
			if (verse::entity* Entity = SelectedEntityWeak.Get())
			{
				UE::SceneGraphUtil::UpdateSelectionRenderData(Entity);
			}
		}

		for (const TWeakObjectPtr<verse::component> SelectedComponentWeak : NewComponentSelection)
		{
			if (verse::component* const Component = SelectedComponentWeak.Get())
			{
				Component->SetRenderAsSelected(ComponentIsSelected(Component));
			}
		}


		UpdateGizmoPivotLocation(NewSelection, NewComponentSelection);

		bSelectionChanged = (NewSelection != PreviousFrameSelection) || (NewComponentSelection != PreviousFrameComponentSelection);
		PreviousFrameSelection = MoveTemp(NewSelection);
		PreviousFrameComponentSelection = MoveTemp(NewComponentSelection);

		bNeedsRefresh = true;
	}

	if (bNeedsRefresh)
	{
		SubobjectEditor->PrePotentialTargetChange();
		SubobjectEditor->UpdateTree();

		// Scroll to the new component selection. Must happen after UpdateTree() since this rebuilds all FSubobjectEditorTreeNode objects
		// and re-applies selection. GetSelectedNodes() called before UpdateTree() would return stale results causing RequestScrollIntoView to fail
		if (bSelectionDirty && bAnyComponentSelected)
		{
			SelectComponentsInSubobjectEditor(PreviousFrameComponentSelection);

			const TArray<FSubobjectEditorTreeNodePtrType> SelectedNodes = SubobjectEditor->GetSelectedNodes();
			if (!SelectedNodes.IsEmpty())
			{
				if (TSharedPtr<SSubobjectEditorDragDropTree> Tree = SubobjectEditor->GetDragDropTree())
				{
					Tree->RequestScrollIntoView(SelectedNodes[0]);
				}
			}
		}

		if (bSelectionDirty && !bAnyComponentSelected)
		{
			// No components are selected, so clear any component-type-compatibility warning that no longer applies
			bComponentSelectionValid = true;

			// A new selection selects the entity root. An unchanged one (e.g. after adding a component) keeps the component selected in the tree.
			if (bSelectionChanged)
			{
				SubobjectEditor->SelectRoot();
			}
			else
			{
				SubobjectEditor->SelectDefaultSubobject();
			}
		}

		UpdateGizmoPivotLocation(QuerySelectedEntities(), QuerySelectedComponents());

		// Invalidate all viewports
		ForEachViewportWidgetRow([](ICoreProvider& Storage, RowHandle WidgetRow)
			{
				const FViewportInvalidationColumn* InvalidationColumn = Storage.GetColumn<FViewportInvalidationColumn>(WidgetRow);
				if (InvalidationColumn && InvalidationColumn->OnInvalidate)
				{
					InvalidationColumn->OnInvalidate->Broadcast();
				}
				return true;
			});

		// Invalidate thumbnail if the thumbnail renderer is enabled
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EntityPrefabEditor.EnablePrefabThumbnails"));
		
		if(CVar && CVar->GetBool())
		{
			if (UEntityPrefab* EntityPrefab = Cast<UEntityPrefab>(GetEditingObject()))
			{
				UEntityPrefabThumbnailRenderer::PrefabChanged(EntityPrefab);
			}
		}
	}
	if (bSelectionDirty)
	{
		bSelectionDirty = false;
	}
	if (bNeedsRefresh)
	{
		bNeedsRefresh = false;
	}

	if (bRebuildFilters)
	{
		TArray<TSharedPtr<FTedsFilter>> Filters;
		CreateFilters(Filters);
		HierarchyViewer->ReplaceFilters(Filters);
		bRebuildFilters = false;
	}

	if (UWorld* World = AdvancedPreviewScene->GetWorld())
	{
		World->Tick(LEVELTICK_All, DeltaTime);
	}
}

TStatId FEntityPrefabToolkit::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FEntityPrefabToolkit, STATGROUP_Tickables);
}

void FEntityPrefabToolkit::ForEachViewportWidgetRow(TFunctionRef<bool(UE::Editor::DataStorage::ICoreProvider&, UE::Editor::DataStorage::RowHandle)> Action) const
{
	using namespace UE::Editor::DataStorage;

	if (!ViewportTabContent || !DataStorage)
	{
		return;
	}

	const TMap<FName, TSharedPtr<IEditorViewportLayoutEntity>>* ViewportLayoutEntities = ViewportTabContent->GetViewports();
	if (!ViewportLayoutEntities)
	{
		return;
	}

	for (const TPair<FName, TSharedPtr<IEditorViewportLayoutEntity>>& ViewportPair : *ViewportLayoutEntities)
	{
		if (!ViewportPair.Value.IsValid())
		{
			continue;
		}

		// Every pane of this editor is created by FEntityPrefabViewportLayout::FactoryViewport, so this cast is on our
		// own layout entity type.
		const TSharedPtr<FEntityPrefabViewportLayoutEntity> LayoutEntity =
			StaticCastSharedPtr<FEntityPrefabViewportLayoutEntity>(ViewportPair.Value);

		const RowHandle WidgetRow = LayoutEntity->GetWidgetRow();
		if (DataStorage->IsRowAvailable(WidgetRow))
		{
			if (!Action(*DataStorage, WidgetRow))
			{
				return;
			}
		}
	}
}

void FEntityPrefabToolkit::ConfigureViewportWidgetRow(UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (DataStorage->IsRowAvailable(PrefabEditorScopeRow))
	{
		DataStorage->CreateRelation(DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow, PrefabEditorScopeRow);
	}

	// TODO: ModeManager should be stored on the scope row instead so all widgets can re-use it
	DataStorage->AddColumn(WidgetRow, FPrefabEditorModeManagerColumn{ .ModeManager = EditorModeManager.Get() });
	DataStorage->AddColumn(WidgetRow, FPrefabEditorPreviewSceneColumn{ .PreviewScene = AdvancedPreviewScene.Get() });

	// The private channel the built-in viewport uses, because FEntityPrefabEditorViewportClient's constructor needs the
	// concrete toolkit. A viewport from another plugin cannot see this column's type and does not need to.
	DataStorage->AddColumn(WidgetRow, FPrefabEditorToolkitColumn{ .Toolkit = StaticCastSharedRef<FEntityPrefabToolkit>(AsShared()) });

	// Lets a viewport ask this editor to frame something without needing to see FEntityPrefabToolkit.
	FPrefabEditorFocusRequestColumn FocusRequestColumn;
	
	FocusRequestColumn.OnRequestFocusOnSelection = MakeShared<FPrefabFocusOnSelection>(
		FPrefabFocusOnSelection::CreateSP(this,&FEntityPrefabToolkit::FocusOnSelection));
	FocusRequestColumn.OnRequestFocusOnPoint = MakeShared<FPrefabFocusOnPoint>(
		FPrefabFocusOnPoint::CreateSP(this, &FEntityPrefabToolkit::FocusOnClickedPoint));
	
	DataStorage->AddColumn(WidgetRow, MoveTemp(FocusRequestColumn));
	
	AddRootEntityColumnsToViewportWidgetRow(WidgetRow);
}

void FEntityPrefabToolkit::AddRootEntityColumnsToViewportWidgetRow(UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;

	verse::entity* Entity = RootEntity.Get();
	if (!DataStorage || !Entity || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	DataStorage->AddColumn(WidgetRow, FPrefabEditorRootEntityColumn{ .RootEntity = Entity });
}

UE::Editor::DataStorage::RowHandle FEntityPrefabToolkit::FindFocusedViewportWidgetRow() const
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !EditorModeManager)
	{
		return InvalidRowHandle;
	}

	const FEditorViewportClient* FocusedViewportClient = EditorModeManager->GetFocusedViewportClient();
	if (!FocusedViewportClient)
	{
		return InvalidRowHandle;
	}

	const TSharedPtr<SEditorViewport> FocusedViewportWidget = FocusedViewportClient->GetEditorViewportWidget();
	if (!FocusedViewportWidget)
	{
		return InvalidRowHandle;
	}

	RowHandle FocusedRow = InvalidRowHandle;
	ForEachViewportWidgetRow([&FocusedViewportWidget, &FocusedRow](ICoreProvider& Storage, RowHandle WidgetRow)
	{
		if (const FViewportEditorViewportColumn* EditorViewportColumn =
				Storage.GetColumn<FViewportEditorViewportColumn>(WidgetRow))
		{
			if (EditorViewportColumn->EditorViewport.Pin() == FocusedViewportWidget)
			{
				FocusedRow = WidgetRow;
				return false;
			}
		}
		return true;
	});

	return FocusedRow;
}

UE::Editor::DataStorage::RowHandle FEntityPrefabToolkit::FindOverlayTargetViewportRow() const
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage)
	{
		return InvalidRowHandle;
	}

	// Prefer the viewport the user is interacting with, as long as it can actually host an overlay.
	const RowHandle FocusedRow = FindFocusedViewportWidgetRow();
	if (DataStorage->GetColumn<FViewportOverlayColumn>(FocusedRow))
	{
		return FocusedRow;
	}

	RowHandle FirstOverlayRow = InvalidRowHandle;
	ForEachViewportWidgetRow([&FirstOverlayRow](ICoreProvider& Storage, RowHandle WidgetRow)
	{
		if (Storage.GetColumn<FViewportOverlayColumn>(WidgetRow))
		{
			FirstOverlayRow = WidgetRow;
			return false;
		}
		
		return true;
	});

	return FirstOverlayRow;
}

UObject* FEntityPrefabToolkit::GetSubobjectEditorContextObject() const
{
	using namespace EntityPrefabToolkitLocals;

	TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	if (HaveSingleElementSelection(SelectedEntities))
	{
		return SelectedEntities[0].Get();
	}

	TArray<TWeakObjectPtr<verse::component>> SelectedComponents = QuerySelectedComponents();
	verse::entity* CommonEntityParent = nullptr;
	if (ComponentsHaveCommonEntity(SelectedComponents, CommonEntityParent))
	{
		return CommonEntityParent;
	}

	// Multi selection is not supported, just show an empty details panel
	return nullptr;
}

void FEntityPrefabToolkit::OnSubobjectEditorSelectionChanged(const TArray<TSharedPtr<FSubobjectEditorTreeNode, ESPMode::ThreadSafe>>& SelectedNodes)
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	TArray<UObject*> SelectedObjects;
	using namespace UE::Editor::DataStorage;
	const ICoreProvider* CoreProvider = nullptr;
	for (FSubobjectEditorTreeNodePtrType NodePtr : SelectedNodes)
	{
		const FSubobjectData* NodeData = NodePtr ? NodePtr->GetDataSource() : nullptr;
		if (NodeData)
		{
			auto AsTedsRow = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
			auto AsSingleUObject = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_SingleUObjectContextObject>();
			if (AsTedsRow)
			{
				if (!CoreProvider)
				{
					CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
					check(CoreProvider);
				}
				
				if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(AsTedsRow->GetRow()))
				{
					for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
					{
						const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row);
						if (UObjectColumn && (CoreProvider->HasColumns<FEntityTag>(Row) || CoreProvider->HasColumns<FEntityComponentTag>(Row)))
						{
							SelectedObjects.Add(UObjectColumn->Object.Get());
						}
					}
				}
			}
			else if (AsSingleUObject)
			{
				SelectedObjects.Add(const_cast<UObject*>(NodeData->GetObject<UObject>()));
			}
		}
	}
	DetailsView->SetObjects(SelectedObjects);
}

bool FEntityPrefabToolkit::SelectionContainsRootEntity() const
{
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();

	for(TWeakObjectPtr<verse::entity> Entity : SelectedEntities)
	{
		if(Entity.IsValid() && IsRootEntity(Entity.Get()))
		{
			return true;
		}
	}

	return false;
}

void FEntityPrefabToolkit::UpdateGizmoPivotLocation(TConstArrayView<TWeakObjectPtr<verse::entity>> EntitySelection, TConstArrayView<TWeakObjectPtr<verse::component>> ComponentSelection)
{
	FVector PivotLocationToUpdate = FVector::ZeroVector;
	bool bHasTransformComponent = false;
	int32 NumTransforms = 0;
	for (TWeakObjectPtr<const verse::entity> SelectedEntityWeak : EntitySelection)
	{
		if (!SelectedEntityWeak.IsValid())
		{
			continue;
		}
		if (const verse::transform_component* TransComp = SelectedEntityWeak->GetComponentByType<verse::transform_component>())
		{
			PivotLocationToUpdate += TransComp->GetGlobalFTransform().GetTranslation();
			bHasTransformComponent = true;
			++NumTransforms;
		}
	}

	if (IsComponentSelectionValid())
	{
		for (TWeakObjectPtr<const verse::component> SelectedComponentWeak : ComponentSelection)
		{
			if (const verse::transform_component* const TransComp = Cast<const verse::transform_component>(SelectedComponentWeak.Get()))
			{
				PivotLocationToUpdate += TransComp->GetGlobalFTransform().GetTranslation();
				bHasTransformComponent = true;
				++NumTransforms;
			}
		}
	}

	PivotLocationToUpdate /= FMath::Max(NumTransforms, 1);

	// Update the gizmo and mode manager
	GetEditorModeManager().SetPivotLocation(PivotLocationToUpdate, false);
	GetEditorModeManager().SetSelectionHasSceneComponent(bHasTransformComponent);
}

bool FEntityPrefabToolkit::IsRootEntity(verse::entity* InEntity) const
{
	return InEntity && RootEntity.Get() == InEntity;
}

UClass* FEntityPrefabToolkit::GetPrefabGeneratedClass() const
{
	if (const UEntityPrefab* Prefab = Cast<UEntityPrefab>(GetEditingObject()))
	{
		return Prefab->GeneratedClass;
	}

	// Cooked prefab: the UEntityPrefab itself was stripped by cooking, so the editing object is the generated class directly
	return Cast<UBlueprintGeneratedClass>(GetEditingObject());
}

UWorld* FEntityPrefabToolkit::GetWorld() const
{
	return AdvancedPreviewScene.IsValid() ? AdvancedPreviewScene->GetWorld() : nullptr;
}

void FEntityPrefabToolkit::SetupQueries()
{
	using namespace UE::Editor::DataStorage::Queries;
	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	
	if(DataStorage && Compatibility)
	{
		// Rebuild the subobject editor tree when selected object requires a sync to world
		// Avoids missed updates when components added
		QueryHandles.Add(DataStorage->RegisterQuery(
		Select(
			TEXT("On Prefab Editor Sync Needed"),
			FObserver::OnAdd<FTypedElementSyncBackToWorldTag>(),
			[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
				{
					bNeedsRefresh = true;
				}
			})
			.Where()
				.All<FEntityTag>()
		 .Compile()));
		
		// Register a query to select an item when the selection column is added to it
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("On Prefab Editor Selection Changed"),
				FObserver::OnAdd<FTypedElementSelectionColumn>(),
				[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn, const FTypedElementUObjectColumn& ObjectColumn)
				{
					if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
					{
						bSelectionDirty = true;
					}
				})
				.Where()
					.Any<FEntityTag, FEntityComponentTag>()
 			.Compile()));

		/* Register a query to select nothing if the currently selected item was deleted
		 * This is fired even when we call ClearSelection() to select an entity, but that is fine because the OnAdd observer
		 * is called after this since we first clear the selection, and then add the selection column to the newly selected item
		 */
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("On Prefab Editor Selection Removed"),
				FObserver::OnRemove<FTypedElementSelectionColumn>(),
				[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn)
				{
					if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
					{
						if (DetailsView)
						{
							// Because our update from selection is deferred, the detail panel update is deferred. However, a
							//  detail panel refresh might be requested and processed before we have a chance to update the
							//  viewed object. In case of undoing a duplication, this results in looking at an invalid entity.
							// So, go ahead and immediately clear the detail panel now, rather than waiting until tick.
							DetailsView->SetObjects(TArray<UObject*>({}));
						}
						bSelectionDirty = true;
					}
				})
			.Compile()));

		// Invalidate the viewport on entity or component addition/removal
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update viewport on Entity add"),
				FObserver::OnAdd<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext& , RowHandle , const FTypedElementWorldColumn& WorldColumn )
				{
					if (WorldColumn.World.Get() == AdvancedPreviewScene->GetWorld())
					{
						bNeedsRefresh = true;
					}
				})
			.Where()
				.Any<FEntityTag, FEntityComponentTag>()
			.Compile()));
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update viewport on Entity remove"),
				FObserver::OnRemove<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle, const FTypedElementWorldColumn& WorldColumn)
				{
					if (WorldColumn.World.Get() == AdvancedPreviewScene->GetWorld())
					{
						bNeedsRefresh = true;
					}
				})
			.Where()
				.Any<FEntityTag, FEntityComponentTag>()
			.Compile()));

		// Archetype components on prefab entities never get FTypedElementWorldColumn (they have no live world),
		// so the world-column observers above never fire for them.  Watch FEntityComponentTag directly so that
		// adding or removing a component on an archetype always triggers a tree rebuild.
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update subobject tree on archetype component add"),
				FObserver::OnAdd<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
				{
					bNeedsRefresh = true;
				})
			.Compile()));

		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update subobject tree on archetype component remove"),
				FObserver::OnRemove<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
				{
					bNeedsRefresh = true;
				})
			.Compile()));
		
		// When a selected component row is deleted (this may happen outside the outliner via Subobjecteditor), fall back to selecting its 
		// owning entity instead of having nothing selected
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Select parent entity when selected component is deleted"),
				FObserver::OnRemove<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext& Context, RowHandle ComponentRow, const FTypedElementSelectionColumn& SelectionColumn)
					{
						if (GetTEDSSelectionSetName() != SelectionColumn.SelectionSet)
						{
							return;
						}

						RowHandle EntityRow = Context.GetParentRow(ComponentRow);
						if (!Context.IsRowAssigned(EntityRow))
						{
							return;
						}

						Context.PushCommand([this, EntityRow]()
							{
								if (Compatibility::FTypedElementColumn* TypedElementCol =
									DataStorage->GetColumn<Compatibility::FTypedElementColumn>(EntityRow))
								{
									if (TypedElementCol->Handle)
									{
										// Select the parent row
										SelectEntities(MakeArrayView(&TypedElementCol->Handle, 1), ESelectionType::Replace);
									}
								}
							});
					})
			.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
			.Compile()));

		// Runs after Verse recompile rebuilds the class hierarchy: recompiling clears and re-adds the class type info
		// rows, and running any earlier would see the hierarchy not yet built (e.g. a component with no children yet).
		// Rebuilds the component filter list, and flags Verse access for a refresh since the lookup needs the class hierarchy to resolve
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update component filters and Verse access on Built Class Hierarchy"),
				FProcessor(EQueryTickPhase::PostPhysics, DataStorage->GetQueryTickGroupName(EQueryTickGroups::Default))
					.MakeActivatable(UE::Editor::DataStorage::TypeInfo::PostClassSetupActionName),
				[this](IQueryContext& Context, const RowHandle*, const FTypedElementClassTypeInfoColumn* ClassTypeColumns)
				{
					bVerseAccessNeedsRefresh.store(true, std::memory_order_relaxed);
					if (!bRebuildFilters.load(std::memory_order_relaxed))
					{
						const UClass* ComponentClass = verse::component::StaticClass();
						for (const FTypedElementClassTypeInfoColumn& ClassTypeColumn :
							MakeArrayView(ClassTypeColumns, static_cast<int32>(Context.GetRowCount())))
						{
							const UClass* ClassTypeInfo = ClassTypeColumn.TypeInfo.Get();
							if (ClassTypeInfo && ClassTypeInfo->IsChildOf(ComponentClass))
							{
								bRebuildFilters.store(true, std::memory_order_relaxed);
								break;
							}
						}
					}
				})
			.Where()
				.Any<FVerseTypeInfoTag>()
			.Compile()));

		// Editing a field's access level changes what the preview can see. Matches only prefab editor scope rows.
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Refresh Prefab Editor Verse access on field access change"),
				FProcessor(EQueryTickPhase::FrameEnd, DataStorage->GetQueryTickGroupName(EQueryTickGroups::Default))
					.MakeActivatable(UE::EntityEditor::VerseFields::FieldAccessChangedActivationName),
				[this](IQueryContext& Context, RowHandle Row, const FPrefabEditorWidgetsPurposeScopeInfo&)
				{
					if (Row == PrefabEditorScopeRow)
					{
						bVerseAccessNeedsRefresh = true;
					}
				})
			.Compile()));

		// Rebuilding this prefab's class replaces the root entity's row. Store the new one so the scope's root row doesn't point at the old one.
		// TODO: Remove this if reinstancing stops destroying TEDS rows.
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update editing scope root row on root entity add"),
				FObserver::OnAdd<FPrefabColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext& Context, RowHandle Row, const FPrefabColumn&, const FTypedElementUObjectColumn& ObjectColumn)
				{
					const UClass* PrefabGeneratedClass = GetPrefabGeneratedClass();
					if (PrefabGeneratedClass == nullptr || ObjectColumn.Object.Get() != PrefabGeneratedClass->GetDefaultObject(/*bCreateIfNeeded=*/ false))
					{
						return;
					}

					Context.PushCommand([this, Row]()
					{
						SetEditingScopeRootRow(Row);
					});
				})
			.Where()
				.All<FEntityTag, FTypedElementClassDefaultObjectTag>()
			.Compile()));

		// Keep the access preview marks on the outliner's cells up to date
		const UScriptStruct* CellWidgetTag = HierarchyViewer ? HierarchyViewer->GetCellWidgetTag() : nullptr;
		if (CellWidgetTag && DataStorage->IsRowAvailable(PrefabEditorScopeRow))
		{
			// A cell's mark depends on other rows (its scope, ancestors and fields), so it's updated in a command after the query
			auto QueueAccessPreviewMarkUpdate = [Storage = DataStorage]
				(IQueryContext& Context, FTedsRowHandle CellWidgetRow, FTedsRowHandle DataRow) -> void
			{
				Context.PushCommand([Storage, CellWidgetRow, DataRow]() -> void
				{
					using namespace UE::EntityEditor::AccessSpecifier;

					if (Storage->IsRowAvailable(CellWidgetRow))
					{
						UpdateCellAccessPreviewMark(*Storage, CellWidgetRow, DataRow);
					}
				});
			};

			// Cells coming into view are marked once they're tagged, so they're drawn unmarked until the command runs
			QueryHandles.Add(DataStorage->RegisterQuery(
				Select(
					TEXT("Mark new Prefab Editor outliner cells"),
					FObserver(FObserver::EEvent::Add, CellWidgetTag).SetExecutionMode(EExecutionMode::GameThread),
					[this, QueueAccessPreviewMarkUpdate](IQueryContext& Context, RowHandle CellWidgetRow, const FTypedElementRowReferenceColumn& RowReference)
					{
						// Only the Mark visualization marks cells
						if (LastAccessPreview.IsPreviewActive() && LastAccessPreview.Visualization == EVerseAccessPreviewVisualization::Mark)
						{
							QueueAccessPreviewMarkUpdate(Context, CellWidgetRow, RowReference.Row);
						}
					})
				.Compile()));

			// The scope row is unique per editor, so it keeps the activation name unique when prefabs share an identifier
			MarkOutlinerForAccessPreviewActivationName = FName(*FString::Printf(TEXT("EntityPrefabEditor.MarkOutlinerForAccessPreview.%llu"),
				PrefabEditorScopeRow.AsNumber()));

			QueryHandles.Add(DataStorage->RegisterQuery(
				Select(
					TEXT("Update access preview marks on Prefab Editor outliner cells"),
					FProcessor(EQueryTickPhase::FrameEnd, DataStorage->GetQueryTickGroupName(EQueryTickGroups::SyncWidgets))
						.SetExecutionMode(EExecutionMode::GameThread)
						.MakeActivatable(MarkOutlinerForAccessPreviewActivationName),
					[QueueAccessPreviewMarkUpdate](IQueryContext& Context, RowHandle CellWidgetRow, const FTypedElementRowReferenceColumn& RowReference)
					{
						QueueAccessPreviewMarkUpdate(Context, CellWidgetRow, RowReference.Row);
					})
				.Where()
					.All(CellWidgetTag)
				.Compile()));
		}
	}
	else
	{
		// If we can't register observers to update our viewports, use the world callbacks for the proxy actors
		OnActorSpawnedHandle = AdvancedPreviewScene->GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateSPLambda(this, [this](AActor*) { InvalidateViewport(); }));
		OnActorDestroyedHandle = AdvancedPreviewScene->GetWorld()->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateSPLambda(this, [this](AActor*) { InvalidateViewport(); }));
	}
}

void FEntityPrefabToolkit::ShutdownQueries()
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage)
	{
		// We probably didn't have TEDS enabled.
		ensure(QueryHandles.IsEmpty());
		return;
	}

	for (QueryHandle Handle : QueryHandles)
	{
		DataStorage->UnregisterQuery(Handle);
	}
	DataStorage->UnregisterQuery(PrefabColumnQueryHandle);
	DataStorage->UnregisterQuery(AlertColumnsQueryHandle);
	QueryHandles.Reset();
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

// This should be called after anything that requires a viewport redraw, including hitproxy redraws.
void FEntityPrefabToolkit::InvalidateViewport()
{
	bNeedsRefresh = true;
}

void FEntityPrefabToolkit::OnComponentsEdited()
{
	bNeedsRefresh = true;
}

void FEntityPrefabToolkit::PostUndo(bool bSuccess)
{
	FSelfRegisteringEditorUndoClient::PostUndo(bSuccess);

	bSelectionDirty = true;
}

void FEntityPrefabToolkit::PostRedo(bool bSuccess)
{
	FSelfRegisteringEditorUndoClient::PostRedo(bSuccess);

	bSelectionDirty = true;
}

FText FEntityPrefabToolkit::GetTabSuffix() const
{
	bool bDirtyState = false;
	TArray<TWeakObjectPtr<verse::entity>> SelectedEntites = QuerySelectedEntities();

	for(TWeakObjectPtr<verse::entity> SelectedEntity : SelectedEntites)
	{
		bDirtyState |= SelectedEntity.IsValid() && SelectedEntity->GetOutermost()->IsDirty();
	}

	return bDirtyState ? LOCTEXT("TabSuffixAsterix", "*") : FBaseAssetToolkit::GetTabSuffix();
}

FName FEntityPrefabToolkit::GetToolkitFName() const
{
	return TEXT("EntityPrefabToolkit");
}

void FEntityPrefabToolkit::SetEditingObject(UObject* InObject)
{
	// Override the default as we want to do our own selection of the details panel
}

#undef LOCTEXT_NAMESPACE
